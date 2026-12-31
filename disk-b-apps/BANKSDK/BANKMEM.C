/* DCC banked shared pool, ABI 1.0: resident BDOS, loader and extent
 * allocator occupy high bank-1 memory. General bmalloc allocations use
 * C800h..DDFFh (5,632 bytes) in 256-byte units.
 */
#include "BANKMEM.H"
#include "BIOSBANK.H"

/* Call is a direct BIOS alias, so all memory APIs share status. */
extern unsigned int bmres;

unsigned int bank_memory_last_error(void)
{
    return bmres;
}

int bank_memory_reset(void)
{
    return bank_bios_reset();
}

bank_memory_handle_t bank_memory_allocate(unsigned int bytes)
{
    unsigned int handle;
    if (!bytes || bytes > BMBIOS_HEAP_BYTES)
    {
        bmres = BANK_BIOS_ARGUMENT;
        return 0;
    }
    handle = bank_bios_allocate(bytes);
    return handle;
}

unsigned int bank_memory_size(bank_memory_handle_t handle)
{
    unsigned int bytes;
    if (!handle || (handle & (BMBIOS_EXTENT_BYTES - 1U)))
    {
        bmres = BANK_BIOS_HANDLE;
        return 0;
    }
    bytes = bank_bios_allocation_size(handle);
    return bytes;
}

unsigned int bank_memory_available(void)
{
    return bank_bios_available();
}

int bank_memory_free(bank_memory_handle_t handle)
{
    if (!handle)
    {
        bmres = BANK_BIOS_OK;
        return 1;
    }
    return bank_bios_free(handle);
}

/* The BIOS checked entries look up the live extent on every call, so no
 * cached bounds can survive free/reset. A valid handle is 256-byte aligned:
 * its page selects the extent and handle+offset is the bank-1 address.
 * Stack on entry to _bxfer: ret, handle, offset, buffer, bytes; A=direction. */
#asm
;@dcc.lto begin _bread
	public _bread
_bread:
	xor a
	jp _bxfer
;@dcc.lto end _bread
;@dcc.lto begin _bwrite
	public _bwrite
_bwrite:
	ld a,1
	jp _bxfer
;@dcc.lto end _bwrite
;@dcc.lto begin _bxfer
	public _bxfer
_bxfer:
	push af
	ld hl,4
	add hl,sp
	ld a,(hl)
	or a
	jr nz,BX_HANDLE
	inc hl
	ld b,(hl)
	inc hl
	ld e,(hl)
	inc hl
	ld a,(hl)
	add a,b
	jr c,BX_ARGUMENT
	ld d,a
	ld a,b
	ex af,af'
	inc hl
	ld c,(hl)
	inc hl
	ld b,(hl)
	inc hl
	ld a,(hl)
	inc hl
	ld h,(hl)
	ld l,a
	push hl
	ld h,b
	ld l,c
	pop bc
	pop af
	or a
	jr nz,BX_WRITE
	ex af,af'
	call 0f806h
	jr BX_RESULT
BX_WRITE:
	ex af,af'
	call 0f809h
BX_RESULT:
	ld l,a
	ld h,0
	ld (_bmres),hl
	ld l,h
	ret c
	inc l
	ret
BX_HANDLE:
	ld hl,3
	jr BX_STATUS
BX_ARGUMENT:
	ld hl,2
BX_STATUS:
	ld (_bmres),hl
	ld hl,0
	pop af
	ret
;@dcc.lto end _bxfer
#endasm
