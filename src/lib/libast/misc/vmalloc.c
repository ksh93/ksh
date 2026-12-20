/***********************************************************************
*                                                                      *
*              This file is part of the ksh 93u+m package              *
*          Copyright (c) 2025-2026 Contributors to ksh 93u+m           *
*                      and is licensed under the                       *
*                 Eclipse Public License, Version 2.0                  *
*                                                                      *
*                A copy of the License is available at                 *
*      https://www.eclipse.org/org/documents/epl-2.0/EPL-2.0.html      *
*         (with md5 checksum 84283fa8859daf213bdda5a9f8d1be1d)         *
*                                                                      *
*                  Martijn Dekker <martijn@inlv.org>                   *
*            Johnothan King <johnothanking@protonmail.com>             *
*                                                                      *
***********************************************************************/

/*
 * New Vmalloc: a small interface around the standard memory allocator
 * that implements allocation regions and automatic initialization.
 */

#include <vmalloc.h>

/*
 * Keep allocations in a doubly linked list.
 */
typedef struct Vmblock
{
	size_t		size;		/* the size of the allocated block	*/
	struct Vmblock	*prev;		/* previous block in list		*/
	struct Vmblock	*next;		/* next block in list			*/
	max_align_t	vblock[];	/* the virtual allocated block, aligned	*/
} Vmblock_t;

#define VBLOCKOFFSET	offsetof(Vmblock_t, vblock)

/*
 * Helper function for failure handling.
 */
static COLD void *fail(Vmalloc_t *vm, size_t size)
{
	if (vm->outofmemory)
		(*vm->outofmemory)(size); /* may abort or longjmp */
	return NULL;
}

/*
 * Open a new region.
 */
Vmalloc_t *vmopen(void)
{
	return calloc(1, sizeof(Vmalloc_t));
}

/*
 * Allocate a block in a region.
 */
static inline void *vmalloc_i(Vmalloc_t *vm, size_t size, int init)
{
	Vmblock_t	*bp;

	if (size > SIZE_MAX - VBLOCKOFFSET)
		return fail(vm, size);
	if (!(bp = init ? calloc(1, size + VBLOCKOFFSET) : malloc(size + VBLOCKOFFSET)))
		return fail(vm, size);
	bp->size = size;
	/* insert at front of list */
	bp->prev = NULL;
	if (bp->next = vm->_list_)
		bp->next->prev = bp;
	vm->_list_ = bp;
	return (char*)bp + VBLOCKOFFSET;
}

void *vmalloc(Vmalloc_t *vm, size_t size)
{
	return vmalloc_i(vm, size, vm->options & VM_INIT);
}

/*
 * Resize a block in a region.
 * If ap is NULL, allocates a new block.
 * If size is 0, ap is freed.
 */
void *vmresize_i(Vmalloc_t *vm, void *ap, size_t size, int init)
{
	Vmblock_t	*bp, *tmp;

	if (!size)
	{
		if (ap)
			vmfree(vm, ap);
		return NULL;
	}
	if (!ap)
		return vmalloc_i(vm, size, init);
	bp = (Vmblock_t*)((char*)ap - VBLOCKOFFSET);
	/* Resize block */
	if (size > SIZE_MAX - VBLOCKOFFSET || !(tmp = realloc(bp, size + VBLOCKOFFSET)))
	{
		if (vm->options & VM_FREEONFAIL)
			vmfree(vm, ap);
		return fail(vm, size);
	}
	if (tmp != bp)
	{
		if (vm->_list_ == bp)
			vm->_list_ = tmp;
		bp = tmp;
		ap = (char*)bp + VBLOCKOFFSET;
		if (bp->prev)
			bp->prev->next = bp;
		if (bp->next)
			bp->next->prev = bp;
	}
	/* Initialize added memory */
	if (init && (size > bp->size))
		memset((char*)ap + bp->size, 0, size - bp->size);
	bp->size = size;
	return ap;
}

void *vmresize(Vmalloc_t *vm, void *ap, size_t size)
{
	return vmresize_i(vm, ap, size, vm->options & VM_INIT);
}

/*
 * Return a copy of s using vmalloc, or NULL on failure.
 */
char *vmstrdup(Vmalloc_t *vm, const char *s)
{
	void		*ap;
	size_t		size;

	size = strlen(s) + 1;
	if (!(ap = vmalloc_i(vm, size, 0)))
		return NULL;
	return memcpy(ap, s, size);
}

/*
 * Free an allocated block from a region.
 */
void vmfree(Vmalloc_t *vm, void *ap)
{
	Vmblock_t	*bp;

	if (!ap)
		return;
	bp = (Vmblock_t*)((char*)ap - VBLOCKOFFSET);
	if (!bp->prev)
		vm->_list_ = bp->next;
	else
		bp->prev->next = bp->next;
	if (bp->next)
		bp->next->prev = bp->prev;
	free(bp);
}

/*
 * Free all allocated memory from a region.
 */
void vmclear(Vmalloc_t *vm)
{
	Vmblock_t	*bp;

	while (bp = vm->_list_)
	{
		vm->_list_ = bp->next;
		free(bp);
	}
}

/*
 * Free a region, including its allocated memory.
 */
void vmclose(Vmalloc_t *vm)
{
	vmclear(vm);
	free(vm);
}
