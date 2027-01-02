/* CP/M platform SDK: shared services, sound, LED display and banked memory.
 * DCC emits application-strip blocks for C functions and objects. The
 * hand-written #asm routines below carry explicit @dcc.lto blocks so
 * dccrtlstrip --strip-apps can remove them independently. String literals get
 * no block: name them as static arrays so unused ones are removed too.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "DXSVC.H"

int inp(unsigned port);
void outp(unsigned port, unsigned value);
int io_wait_completion(void);
void io_write_request(const void *request, unsigned byte_count);
void io_read_response(void *response, unsigned byte_count);
void io_drain_response(unsigned byte_count);
void io_abort_timer(int error_code);
int io_print_error(int error_code);
int io_fail_service(int error_code);

/* Assembly needs an external symbol for the diagnostic setting. */
int io_diagnostics = 1;

int svc_error_output(int enabled)
{
    int previous = io_diagnostics;
    io_diagnostics = enabled != 0;
    return previous;
}

/* Native tests supply mocked primitives; dcc always uses this assembly.
 * Caller cleans arguments; HL returns int; IX/IY and interrupt state survive.
 * AF/BC/DE/HL are scratch. Ports use immediate IN/OUT, not ED block I/O.
 * Tab indentation keeps inline text within dcc's 8K pending-assembly buffer.
 */
#if defined(_DCC_) && !defined(DXSVC_C_REFERENCE) && !defined(__INTELLISENSE__) && !defined(__clang__)
#asm
;@dcc.lto begin _io_print_error
	public _io_print_error
	extrn __pchr
_io_print_error:
	; Local and wire error codes are bytes; the result is a signed int.
	push ix
	ld ix,0
	add ix,sp
	ld a,(_io_diagnostics)
	or a
	jp z,ERROR_RETURN
	ld hl,SERVICE_ERROR_MESSAGE
ERROR_MESSAGE_LOOP:
	ld a,(hl)
	or a
	jr z,ERROR_HUNDREDS
	inc hl
	push hl
	call ERROR_PUT_CHAR
	pop hl
	jr ERROR_MESSAGE_LOOP
ERROR_HUNDREDS:
	ld e,(ix+4)
	ld d,0
	ld a,e
ERROR_HUNDREDS_LOOP:
	cp 100
	jr c,ERROR_HUNDREDS_DONE
	sub 100
	inc d
	jr ERROR_HUNDREDS_LOOP
ERROR_HUNDREDS_DONE:
	ld e,a
	ld a,d
	or a
	jr z,ERROR_TENS
	add a,48
	call ERROR_PUT_CHAR
ERROR_TENS:
	ld d,0
	ld a,e
ERROR_TENS_LOOP:
	cp 10
	jr c,ERROR_TENS_DONE
	sub 10
	inc d
	jr ERROR_TENS_LOOP
ERROR_TENS_DONE:
	ld e,a
	ld a,d
	or a
	jr nz,ERROR_PRINT_TENS
	ld a,(ix+4)
	cp 100
	jr c,ERROR_ONES
	ld a,d
ERROR_PRINT_TENS:
	add a,48
	call ERROR_PUT_CHAR
ERROR_ONES:
	ld a,e
	add a,48
	call ERROR_PUT_CHAR
	ld a,13
	call ERROR_PUT_CHAR
	ld a,10
	call ERROR_PUT_CHAR
ERROR_RETURN:
	ld e,(ix+4)
	ld d,(ix+5)
	ld hl,0
	or a
	sbc hl,de
	pop ix
	ret
ERROR_PUT_CHAR:
	push de
	ld l,a
	ld h,0
	push hl
	call __pchr
	pop bc
	pop de
	ret
SERVICE_ERROR_MESSAGE:
	db 13,10,'Service I/O error ',0
;@dcc.lto end _io_print_error

;@dcc.lto begin _io_fail_service
	public _io_fail_service
_io_fail_service:
	ld a,1
	out (2),a
	jp _io_print_error
SERVICE_FAIL_RETURN:
	ld sp,ix
	push hl
	call _io_fail_service
	pop bc
	pop ix
	ret
;@dcc.lto end _io_fail_service

;@dcc.lto begin _svc_begin_request
	public _svc_begin_request
_svc_begin_request:
	push ix
	ld ix,0
	add ix,sp
	ld l,(ix+6)
	ld h,(ix+7)
	ld a,h
	or l
	jr z,BEGIN_INVALID
	ld a,h
	cp 8
	jr c,BEGIN_READY
	jr nz,BEGIN_INVALID
	ld a,l
	or a
	jr nz,BEGIN_INVALID
BEGIN_READY:
	in a,(2)
	or a
	jr nz,BEGIN_BUSY
	ld a,(ix+4)
	out (2),a
	in a,(2)
	cp 3
	jr nz,BEGIN_BAD_STATE
	ld a,(ix+6)
	out (3),a
	ld a,(ix+7)
	out (3),a
	ld hl,0
	pop ix
	ret
BEGIN_INVALID:
	ld hl,3
	jp SERVICE_FAIL_RETURN
BEGIN_BUSY:
	ld hl,8
	jp SERVICE_FAIL_RETURN
BEGIN_BAD_STATE:
	ld hl,1
	jp SERVICE_FAIL_RETURN
;@dcc.lto end _svc_begin_request

;@dcc.lto begin _svc_finish_response
	public _svc_finish_response
_svc_finish_response:
	push ix
	ld ix,0
	add ix,sp
	; Four private bytes hold status, error code and the reply length.
	ld hl,-4
	add hl,sp
	ld sp,hl
	ld l,(ix+6)
	ld h,(ix+7)
	ld a,h
	cp 8
	jr c,FINISH_CHECK_BUFFER
	jp nz,FINISH_INVALID
	ld a,l
	or a
	jp nz,FINISH_INVALID
FINISH_CHECK_BUFFER:
	ld a,h
	or l
	jr z,FINISH_WAIT
	ld a,(ix+4)
	or (ix+5)
	jp z,FINISH_INVALID
FINISH_WAIT:
	call _io_wait_completion
	ld a,l
	cp 4
	jp z,FINISH_TIMEOUT
	cp 1
	jp z,FINISH_COMPLETE
	cp 2
	jr z,FINISH_READ_LENGTH
	cp 255
	jp nz,FINISH_BAD_STATE
FINISH_READ_LENGTH:
	ld (ix-1),a
	in a,(4)
	ld e,a
	ld (ix-4),a
	in a,(4)
	ld d,a
	ld (ix-3),a
	cp 8
	jr c,FINISH_PAYLOAD
	jp nz,FINISH_INVALID
	ld a,e
	or a
	jp nz,FINISH_INVALID
FINISH_PAYLOAD:
	ld (ix-2),8
	ld a,(ix-1)
	cp 255
	jr nz,FINISH_COPY
	ld a,d
	or e
	jr z,FINISH_DRAIN
	in a,(4)
	ld (ix-2),a
	dec de
	jr FINISH_DRAIN
FINISH_COPY:
	ld l,(ix+6)
	ld h,(ix+7)
	or a
	sbc hl,de
	jr nc,FINISH_COPY_ALL
	ld c,(ix+6)
	ld b,(ix+7)
	ex de,hl
	or a
	sbc hl,bc
	jr FINISH_READ
FINISH_COPY_ALL:
	ld c,e
	ld b,d
	ld hl,0
FINISH_READ:
	push hl
	push bc
	ld l,(ix+4)
	ld h,(ix+5)
	push hl
	call _io_read_response
	pop bc
	pop bc
	pop de
FINISH_DRAIN:
	push de
	call _io_drain_response
	pop bc
	ld a,(ix-1)
	cp 255
	jr z,FINISH_SERVICE_ERROR
	ld e,(ix-4)
	ld d,(ix-3)
	ld l,(ix+6)
	ld h,(ix+7)
	or a
	sbc hl,de
	ld hl,19
	jp c,SERVICE_FAIL_RETURN
	ex de,hl
	jr FINISH_RETURN
FINISH_SERVICE_ERROR:
	ld l,(ix-2)
	ld h,0
	jp SERVICE_FAIL_RETURN
FINISH_COMPLETE:
	xor a
	out (2),a
	ld hl,0
FINISH_RETURN:
	ld sp,ix
	pop ix
	ret
FINISH_INVALID:
	ld hl,3
	jp SERVICE_FAIL_RETURN
FINISH_TIMEOUT:
	ld hl,7
	jp SERVICE_FAIL_RETURN
FINISH_BAD_STATE:
	ld hl,8
	jp SERVICE_FAIL_RETURN
;@dcc.lto end _svc_finish_response
#endasm
#endif

/* Assembly needs a stable external symbol rather than dcc's static mangling. */
void io_abort_timer(int error_code)
{
    io_print_error(error_code);
    exit(1);
}

#if defined(_DCC_) && !defined(DXSVC_C_REFERENCE) && !defined(__INTELLISENSE__) && !defined(__clang__)
#asm
;@dcc.lto begin _io_wait_completion
	public _io_wait_completion
_io_wait_completion:
	ld d,100
WAIT_BATCH:
	ld bc,65535
WAIT_POLL:
	in a,(2)
	cp 4
	jr nz,WAIT_RETURN
	dec bc
	ld a,b
	or c
	jr nz,WAIT_POLL
	dec d
	jr nz,WAIT_BATCH
	ld a,4
WAIT_RETURN:
	ld l,a
	ld h,0
	ret
;@dcc.lto end _io_wait_completion

;@dcc.lto begin _io_write_request
	public _io_write_request
_io_write_request:
	push ix
	ld ix,0
	add ix,sp
	ld l,(ix+4)
	ld h,(ix+5)
	ld c,(ix+6)
	ld b,(ix+7)
	ld a,b
	or c
	jr z,WRITE_RETURN
WRITE_LOOP:
	ld a,(hl)
	out (3),a
	inc hl
	dec bc
	ld a,b
	or c
	jr nz,WRITE_LOOP
WRITE_RETURN:
	pop ix
	ret
;@dcc.lto end _io_write_request

;@dcc.lto begin _io_read_response
	public _io_read_response
_io_read_response:
	push ix
	ld ix,0
	add ix,sp
	ld l,(ix+4)
	ld h,(ix+5)
	ld c,(ix+6)
	ld b,(ix+7)
	ld a,b
	or c
	jr z,READ_RETURN
READ_LOOP:
	in a,(4)
	ld (hl),a
	inc hl
	dec bc
	ld a,b
	or c
	jr nz,READ_LOOP
READ_RETURN:
	pop ix
	ret
;@dcc.lto end _io_read_response

;@dcc.lto begin _io_drain_response
	public _io_drain_response
_io_drain_response:
	push ix
	ld ix,0
	add ix,sp
	ld c,(ix+4)
	ld b,(ix+5)
	ld a,b
	or c
	jr z,DRAIN_RETURN
DRAIN_LOOP:
	in a,(4)
	dec bc
	ld a,b
	or c
	jr nz,DRAIN_LOOP
DRAIN_RETURN:
	pop ix
	ret
;@dcc.lto end _io_drain_response

;@dcc.lto begin _svc_start_timer
	public _svc_start_timer
_svc_start_timer:
	ld hl,2
	add hl,sp
	ld e,(hl)
	inc hl
	ld a,(hl)
	or a
	jp nz,TIMER_INVALID_ARGUMENT
	ld a,e
	cp 4
	jp nc,TIMER_INVALID_ARGUMENT
	inc hl
	ld c,(hl)
	inc hl
	ld b,(hl)
	cp 3
	jr c,TIMER_WRITE_DURATION
	ld a,b
	or a
	jp nz,TIMER_INVALID_ARGUMENT
TIMER_WRITE_DURATION:
	ld a,e
	add a,16
	out (23),a
	ld a,c
	out (23),a
	ld a,e
	cp 3
	jr z,TIMER_START_RETURN
	ld a,b
	out (23),a
TIMER_START_RETURN:
	ld hl,0
	ret
;@dcc.lto end _svc_start_timer

;@dcc.lto begin _svc_timer_active
	public _svc_timer_active
_svc_timer_active:
	ld hl,2
	add hl,sp
	ld e,(hl)
	inc hl
	ld a,(hl)
	or a
	jp nz,TIMER_INVALID_ARGUMENT
	ld a,e
	cp 4
	jp nc,TIMER_INVALID_ARGUMENT
	add a,32
	out (23),a
	in a,(23)
	cp 2
	jr nc,TIMER_INVALID_REPLY
	ld l,a
	ld h,0
	ret
TIMER_INVALID_REPLY:
	xor a
	out (23),a
	jp TIMER_INVALID_ARGUMENT
;@dcc.lto end _svc_timer_active

;@dcc.lto begin _svc_access_stopwatch
	public _svc_access_stopwatch
_svc_access_stopwatch:
	ld hl,2
	add hl,sp
	ld e,(hl)
	inc hl
	ld a,(hl)
	or a
	jp nz,TIMER_INVALID_ARGUMENT
	ld a,e
	cp 3
	jp nc,TIMER_INVALID_ARGUMENT
	inc hl
	ld c,(hl)
	inc hl
	ld a,(hl)
	or a
	jp nz,TIMER_INVALID_ARGUMENT
	ld a,c
	cp 3
	jp nc,TIMER_INVALID_ARGUMENT
	or a
	jr z,STOPWATCH_RESET
	inc hl
	ld a,(hl)
	inc hl
	ld h,(hl)
	ld l,a
	or h
	jr z,TIMER_NULL_RESPONSE
	ld a,c
	rlca
	rlca
	rlca
	rlca
	add a,64
	add a,e
	out (23),a
	in a,(23)
	ld (hl),a
	inc hl
	in a,(23)
	ld (hl),a
	inc hl
	in a,(23)
	ld (hl),a
	inc hl
	in a,(23)
	ld (hl),a
	ld hl,4
	ret
STOPWATCH_RESET:
	ld a,e
	add a,64
	out (23),a
	ld hl,0
	ret
TIMER_NULL_RESPONSE:
	ld hl,3
	jr TIMER_REPORT_ERROR
;@dcc.lto end _svc_access_stopwatch

;@dcc.lto begin TIMER_INVALID_ARGUMENT
TIMER_INVALID_ARGUMENT:
	ld hl,4
TIMER_REPORT_ERROR:
	push hl
	call _io_abort_timer
	pop bc
	ret
;@dcc.lto end TIMER_INVALID_ARGUMENT
#endasm
#endif

#if !defined(_DCC_) || defined(DXSVC_C_REFERENCE) || defined(__INTELLISENSE__) || defined(__clang__)
int io_print_error(int error_code)
{
    const char *message = "\r\nService I/O error ";
    int remaining_value = error_code, digit = 0;

    if (!io_diagnostics)
        return -error_code;
    while (*message)
        putchar(*message++);
    while (remaining_value >= 100) {
        remaining_value -= 100;
        ++digit;
    }
    if (digit)
        putchar('0' + digit);
    digit = 0;
    while (remaining_value >= 10) {
        remaining_value -= 10;
        ++digit;
    }
    if (digit || error_code >= 100)
        putchar('0' + digit);
    putchar('0' + remaining_value);
    putchar('\r');
    putchar('\n');
    return -error_code;
}

int io_fail_service(int error_code)
{
    outp(SERVICE_COMMAND_PORT, 1);
    return io_print_error(error_code);
}
#endif

#if !defined(_DCC_) || defined(DXSVC_C_REFERENCE) || defined(__INTELLISENSE__) || defined(__clang__)
int svc_begin_request(int service_group, int request_length)
{
    if (request_length < 1 || request_length > SERVICE_MAX_PAYLOAD)
        return io_fail_service(3);
    if (inp(SERVICE_COMMAND_PORT) != 0)
        return io_fail_service(8);
    outp(SERVICE_COMMAND_PORT, service_group);
    if (inp(SERVICE_COMMAND_PORT) != 3)
        return io_fail_service(1);
    outp(SERVICE_REQUEST_PORT, request_length & 255);
    outp(SERVICE_REQUEST_PORT, request_length >> 8);
    return 0;
}
#endif

static inline void write_request_byte(int byte)
{
    outp(SERVICE_REQUEST_PORT, byte);
}

#if !defined(_DCC_) || defined(DXSVC_C_REFERENCE) || defined(__INTELLISENSE__) || defined(__clang__)
int svc_finish_response(void *response, int response_capacity)
{
    int status, error_code;
    unsigned response_length, remaining_length, copy_length, length_high_byte;

    if (response_capacity < 0 || response_capacity > SERVICE_MAX_PAYLOAD ||
        (response_capacity > 0 && !response))
        return io_fail_service(3);
    /* CP/M has no independent clock while the shared channel is occupied.
       This finite polling budget is not a calibrated seconds timeout. */
    status = io_wait_completion();
    if (status == 4)
        return io_fail_service(7);
    if (status == 1) {
        outp(SERVICE_COMMAND_PORT, 0);
        return 0;
    }
    if (status != 2 && status != 255)
        return io_fail_service(8);
    response_length = inp(SERVICE_RESPONSE_PORT) & 255;
    length_high_byte = inp(SERVICE_RESPONSE_PORT) & 255;
    response_length |= length_high_byte << 8;
    if (response_length > SERVICE_MAX_PAYLOAD)
        return io_fail_service(3);
    error_code = 8;
    remaining_length = response_length;
    if (status == 255) {
        if (remaining_length != 0) {
            error_code = inp(SERVICE_RESPONSE_PORT) & 255;
            --remaining_length;
        }
    } else {
        copy_length = response_length;
        if (copy_length > (unsigned)response_capacity)
            copy_length = response_capacity;
        remaining_length -= copy_length;
        io_read_response(response, copy_length);
    }
    io_drain_response(remaining_length);
    if (status == 255)
        return io_fail_service(error_code);
    if (response_length > (unsigned)response_capacity)
        return io_fail_service(19);
    return response_length;
}
#endif

int svc_call_service(int service_group, const void *request, int request_length,
                 void *response, int response_capacity)
{
    int result;

    if (!request || response_capacity < 0 || response_capacity > SERVICE_MAX_PAYLOAD ||
        (response_capacity > 0 && !response))
        return io_fail_service(3);
    result = svc_begin_request(service_group, request_length);
    if (result < 0)
        return result;
    io_write_request(request, request_length);
    return svc_finish_response(response, response_capacity);
}

int svc_operation_send(int service_group, int operation, const void *request,
                   int request_length, void *response, int response_capacity)
{
    int result;

    if (request_length < 0 || request_length >= SERVICE_MAX_PAYLOAD ||
        (request_length > 0 && !request) || response_capacity < 0 ||
        response_capacity > SERVICE_MAX_PAYLOAD || (response_capacity > 0 && !response))
        return io_fail_service(3);
    result = svc_begin_request(service_group, request_length + 1);
    if (result < 0)
        return result;
    write_request_byte(operation);
    io_write_request(request, request_length);
    return svc_finish_response(response, response_capacity);
}

int svc_get_text(int service_group, int operation, char *response, int response_capacity)
{
    int response_length;

    if (response_capacity < 1 || !response)
        return io_fail_service(3);
    response_length = svc_operation_send(service_group, operation, NULL, 0,
                                      response, response_capacity - 1);
    if (response_length < 0) {
        response[0] = 0;
        return response_length;
    }
    response[response_length] = 0;
    return response_length;
}

int svc_query_text(int service_group, int operation, int selector, char *response,
                int response_capacity)
{
    unsigned char request[2];
    int response_length;

    if (response_capacity < 1 || !response)
        return io_fail_service(3);
    request[0] = operation;
    request[1] = selector;
    response_length = svc_call_service(service_group, request, 2,
                                    response, response_capacity - 1);
    if (response_length < 0) {
        response[0] = 0;
        return response_length;
    }
    response[response_length] = 0;
    return response_length;
}

int svc_z80_clock_mhz(void)
{
    char text[4];
    int length, i, mhz = 0;

    length = svc_query_text(SERVICE_GROUP_UTILITY, SERVICE_UTILITY_SYSTEM_INFO,
                            SERVICE_INFO_Z80_CLOCK_MHZ, text, sizeof(text));
    if (length < 0)
        return length;
    for (i = 0; i < length; ++i) {
        if (text[i] < '0' || text[i] > '9')
            return io_fail_service(4);
        mhz = mhz * 10 + (text[i] - '0');
    }
    return mhz ? mhz : io_fail_service(4);
}

unsigned svc_random_u16(void)
{
    unsigned char request[1], response[2];
    unsigned random_value, high_byte;
    int result;

    request[0] = 0;
    result = svc_call_service(SERVICE_GROUP_UTILITY, request, 1, response, 2);
    if (result != 2) {
        if (result >= 0)
            io_fail_service(3);
        exit(1);
    }
    random_value = response[0];
    high_byte = response[1];
    random_value |= high_byte << 8;
    return random_value;
}

/* Speaker options {flags, pitch, speed} and the last request ID. */
unsigned char io_sound[4] = {0, 100, 100, 0};

void snd_options(int flags, int pitch, int speed)
{
    io_sound[0] = flags;
    io_sound[1] = pitch;
    io_sound[2] = speed;
}

int snd_init(void)
{
    snd_options(0, 100, 100);
    inp(SOUND_PORT);
    outp(SOUND_PORT, 0);
    if (inp(SOUND_PORT) != SOUND_PROTOCOL_VERSION)
        return 0;
    snd_stop();
    while (snd_event())
        ;
    return 1;
}

/* Speaker packets: an IN restarts framing, then each byte is one OUT.
 * snd_fx walks a per-effect field layout: 1 = byte (remembered as a count),
 * 2 = big-endian word, 3 = pointer to count {word, word} pairs.
 * Layouts share suffixes, so the ten effects need 24 bytes.
 */
#if defined(_DCC_) && !defined(DXSVC_C_REFERENCE) && !defined(__INTELLISENSE__) && !defined(__clang__)
#asm
;@dcc.lto begin SND_NEXT_ID
SND_NEXT_ID:
	ld a,(_io_sound+3)
	inc a
	jr nz,SND_ID_READY
	inc a
SND_ID_READY:
	ld (_io_sound+3),a
	ret
;@dcc.lto end SND_NEXT_ID

;@dcc.lto begin _snd_fx
	public _snd_fx
_snd_fx:
	ld hl,5
	add hl,sp
	ld a,(hl)
	dec hl
	or a
	jr nz,SND_FX_UNKNOWN
	ld a,(hl)
	dec a
	cp 10
	jr nc,SND_FX_UNKNOWN
	add a,a
	ld e,a
	ld d,0
	ld hl,SND_LAYOUTS
	add hl,de
	ld e,(hl)
	inc hl
	ld d,(hl)
	in a,(21)
	ld a,16
	out (21),a
	call SND_NEXT_ID
	out (21),a
	ld hl,2
	add hl,sp
	ld a,(hl)
	out (21),a
	ld a,(_io_sound)
	out (21),a
	ld a,(_io_sound+1)
	out (21),a
	ld a,(_io_sound+2)
	out (21),a
	inc hl
	inc hl
	ld a,(hl)
	out (21),a
SND_FX_NEXT:
	inc hl
	inc hl
SND_FX_FIELD:
	ld a,(de)
	inc de
	dec a
	jr z,SND_FX_BYTE
	dec a
	jr z,SND_FX_WORD
	dec a
	jr nz,SND_FX_RETURN
	ld a,(hl)
	inc hl
	ld h,(hl)
	ld l,a
	ld a,c
	add a,a
	jr z,SND_FX_RETURN
	ld b,a
SND_FX_ARRAY:
	ld e,(hl)
	inc hl
	ld a,(hl)
	inc hl
	out (21),a
	ld a,e
	out (21),a
	djnz SND_FX_ARRAY
	jr SND_FX_RETURN
SND_FX_BYTE:
	ld a,(hl)
	ld c,a
	out (21),a
	jr SND_FX_NEXT
SND_FX_WORD:
	inc hl
	ld a,(hl)
	out (21),a
	dec hl
	ld a,(hl)
	out (21),a
	jr SND_FX_NEXT
SND_FX_UNKNOWN:
	ld hl,0
	ret
SND_FX_RETURN:
	ld a,(_io_sound+3)
	ld l,a
	ld h,0
	ret
SND_LAYOUTS:
	dw SND_L_TONE,SND_L_SWEEP,SND_L_SIREN,SND_L_SEQUENCE,SND_L_SEGMENTS
	dw SND_L_PULSES,SND_L_SIREN,SND_L_ARPEGGIO,SND_L_GATE,SND_L_PRESET
SND_L_PULSES:
	db 1,2,2,2,2,0
SND_L_SIREN:
	db 2
SND_L_GATE:
	db 2
SND_L_SWEEP:
	db 2
SND_L_TONE:
	db 2,2,0
SND_L_SEQUENCE:
	db 1,2,3
SND_L_SEGMENTS:
	db 1,2,2,3
SND_L_ARPEGGIO:
	db 2,2,2
SND_L_PRESET:
	db 1,0
;@dcc.lto end _snd_fx

;@dcc.lto begin SND_COMMAND
SND_COMMAND:
	in a,(21)
	ld a,b
	out (21),a
	call SND_NEXT_ID
	out (21),a
	ld l,a
	ld h,0
	ret
;@dcc.lto end SND_COMMAND

;@dcc.lto begin _snd_stop
	public _snd_stop
_snd_stop:
	ld b,17
	jp SND_COMMAND
;@dcc.lto end _snd_stop

;@dcc.lto begin _snd_clear
	public _snd_clear
_snd_clear:
	ld b,19
	jp SND_COMMAND
;@dcc.lto end _snd_clear

;@dcc.lto begin _snd_update
	public _snd_update
_snd_update:
	ld b,18
	call SND_COMMAND
	ld c,l
	ld hl,2
	add hl,sp
	ld b,4
SND_UPDATE_BYTE:
	ld a,(hl)
	out (21),a
	inc hl
	inc hl
	djnz SND_UPDATE_BYTE
	ld b,2
SND_UPDATE_WORD:
	inc hl
	ld a,(hl)
	out (21),a
	dec hl
	ld a,(hl)
	out (21),a
	inc hl
	inc hl
	djnz SND_UPDATE_WORD
	ld l,c
	ld h,0
	ret
;@dcc.lto end _snd_update

;@dcc.lto begin _snd_read
	public _snd_read
_snd_read:
	ld hl,2
	add hl,sp
	ld a,(hl)
	inc hl
	ld h,(hl)
	ld l,a
	in a,(21)
	xor a
	out (21),a
	ld b,19
SND_READ_BYTE:
	in a,(21)
	ld (hl),a
	inc hl
	djnz SND_READ_BYTE
	ret
;@dcc.lto end _snd_read

;@dcc.lto begin _snd_busy
	public _snd_busy
_snd_busy:
	in a,(21)
	xor a
	out (21),a
	in a,(21)
	in a,(21)
	in a,(21)
	ld l,a
	ld h,0
	ret
;@dcc.lto end _snd_busy

;@dcc.lto begin _snd_wait
	public _snd_wait
_snd_wait:
	call _snd_busy
	ld a,l
	or a
	jr nz,_snd_wait
	ret
;@dcc.lto end _snd_wait

;@dcc.lto begin _snd_event
	public _snd_event
_snd_event:
	in a,(21)
	xor a
	out (21),a
	ld b,11
SND_EVENT_SKIP:
	in a,(21)
	djnz SND_EVENT_SKIP
	in a,(21)
	ld d,a
	in a,(21)
	ld e,a
	in a,(21)
	ld l,a
	in a,(21)
	ld h,a
	or a
	jr z,SND_EVENT_NONE
	ld a,20
	out (21),a
	ld a,d
	out (21),a
	ld a,e
	out (21),a
	ret
SND_EVENT_NONE:
	ld l,a
	ret
;@dcc.lto end _snd_event
#endasm
#endif

#if !defined(_DCC_) || defined(DXSVC_C_REFERENCE) || defined(__INTELLISENSE__) || defined(__clang__)
#include <stdarg.h>

static int sound_command(int command)
{
    inp(SOUND_PORT);
    outp(SOUND_PORT, command);
    if (!++io_sound[3])
        ++io_sound[3];
    outp(SOUND_PORT, io_sound[3]);
    return io_sound[3];
}

static void sound_word(unsigned value)
{
    outp(SOUND_PORT, (value >> 8) & 255);
    outp(SOUND_PORT, value & 255);
}

int snd_fx(int priority, int effect, ...)
{
    static const unsigned char layouts[10][5] = {
        {2, 2}, {2, 2, 2}, {2, 2, 2, 2, 2}, {1, 2, 3}, {1, 2, 2, 3},
        {1, 2, 2, 2, 2}, {2, 2, 2, 2, 2}, {2, 2, 2, 1}, {2, 2, 2, 2}, {1}
    };
    const unsigned char *field;
    const unsigned short *pairs;
    unsigned count = 0, i;
    int id;
    va_list ap;

    if (effect < 1 || effect > 10)
        return 0;
    id = sound_command(16);
    outp(SOUND_PORT, priority & 255);
    outp(SOUND_PORT, io_sound[0]);
    outp(SOUND_PORT, io_sound[1]);
    outp(SOUND_PORT, io_sound[2]);
    outp(SOUND_PORT, effect);
    va_start(ap, effect);
    for (field = layouts[effect - 1]; field < layouts[effect - 1] + 5 && *field; ++field) {
        if (*field == 1) {
            count = va_arg(ap, int) & 255;
            outp(SOUND_PORT, count);
        } else if (*field == 2) {
            sound_word(va_arg(ap, unsigned));
        } else {
            pairs = va_arg(ap, const unsigned short *);
            for (i = 0; i < 2 * count; ++i)
                sound_word(pairs[i]);
        }
    }
    va_end(ap);
    return id;
}

int snd_stop(void)
{
    return sound_command(17);
}

int snd_clear(void)
{
    return sound_command(19);
}

int snd_update(int target, int mask, int pitch, int speed, unsigned depth_hz,
               unsigned period_ms)
{
    int id = sound_command(18);

    outp(SOUND_PORT, target & 255);
    outp(SOUND_PORT, mask & 255);
    outp(SOUND_PORT, pitch & 255);
    outp(SOUND_PORT, speed & 255);
    sound_word(depth_hz);
    sound_word(period_ms);
    return id;
}

void snd_read(unsigned char *status)
{
    int i;

    inp(SOUND_PORT);
    outp(SOUND_PORT, 0);
    for (i = 0; i < SND_STATUS_BYTES; ++i)
        status[i] = inp(SOUND_PORT);
}

int snd_busy(void)
{
    inp(SOUND_PORT);
    outp(SOUND_PORT, 0);
    inp(SOUND_PORT);
    inp(SOUND_PORT);
    return inp(SOUND_PORT) & 255;
}

void snd_wait(void)
{
    while (snd_busy())
        ;
}

int snd_event(void)
{
    unsigned char status[SND_S_EVENT_TYPE + 1];
    int i;

    inp(SOUND_PORT);
    outp(SOUND_PORT, 0);
    for (i = 0; i <= SND_S_EVENT_TYPE; ++i)
        status[i] = inp(SOUND_PORT);
    if (!status[SND_S_EVENT_TYPE])
        return 0;
    outp(SOUND_PORT, 20);
    outp(SOUND_PORT, status[SND_S_EVENT_SEQUENCE]);
    outp(SOUND_PORT, status[SND_S_EVENT_SEQUENCE + 1]);
    return (status[SND_S_EVENT_TYPE] << 8) | status[SND_S_EVENT_ID];
}
#endif

/* LED display packets: an IN restarts framing and reports the display, then
 * each byte is one OUT. Values that do not fit return before any port access.
 */
#if defined(_DCC_) && !defined(DXSVC_C_REFERENCE) && !defined(__INTELLISENSE__) && !defined(__clang__)
#asm
;@dcc.lto begin _led_dec
	public _led_dec
_led_dec:
	; The high word must be 0 (0..9999) or FFFFh (-999..-1).
	ld hl,2
	add hl,sp
	ld e,(hl)
	inc hl
	ld d,(hl)
	inc hl
	ld a,(hl)
	inc hl
	cp (hl)
	jp nz,LED_SKIP
	ld hl,55536
	or a
	jr z,LED_DEC_RANGE
	inc a
	jp nz,LED_SKIP
	ld hl,64536
	or a
	sbc hl,de
	jp nc,LED_SKIP
	jr LED_DEC_SEND
LED_DEC_RANGE:
	add hl,de
	jp c,LED_SKIP
LED_DEC_SEND:
	ld b,1
	jp LED_SEND_WORD
;@dcc.lto end _led_dec

;@dcc.lto begin _led_hex
	public _led_hex
_led_hex:
	ld hl,2
	add hl,sp
	ld e,(hl)
	inc hl
	ld d,(hl)
	inc hl
	ld a,(hl)
	inc hl
	or (hl)
	jp nz,LED_SKIP
	ld b,2
	jp LED_SEND_WORD
;@dcc.lto end _led_hex

;@dcc.lto begin LED_SEND_WORD
LED_SEND_WORD:
	in a,(22)
	dec a
	jr nz,LED_SKIP
	ld a,b
	out (22),a
	ld a,e
	out (22),a
	ld a,d
	out (22),a
	ld hl,1
	ret
LED_SKIP:
	ld hl,0
	ret
;@dcc.lto end LED_SEND_WORD
#endasm
#else
static int led_send_word(int operation, unsigned value)
{
    if (!led_present())
        return 0;
    outp(LED_PORT, operation);
    outp(LED_PORT, value & 255);
    outp(LED_PORT, (value >> 8) & 255);
    return 1;
}

int led_dec(long value)
{
    if (value < -999L || value > 9999L)
        return 0;
    return led_send_word(1, (unsigned)value);
}

int led_hex(unsigned long value)
{
    if (value > 0xffffUL)
        return 0;
    return led_send_word(2, (unsigned)value);
}
#endif

int led_present(void)
{
    return inp(LED_PORT) == 1;
}

int led_text(const char *text)
{
    unsigned char cells[4];
    int count = 0, character, i;

    while ((character = *text++) != 0) {
        if (character == '.' && count && cells[count - 1] < 128)
            cells[count - 1] |= 128;
        else if (count == 4 || character < 32 || character > 126)
            return 0;
        else
            cells[count++] = character;
    }
    if (!led_present())
        return 0;
    outp(LED_PORT, 3);
    for (i = 0; i < 4; ++i)
        outp(LED_PORT, i < count ? cells[i] : ' ');
    return 1;
}

int led_bright(int level)
{
    if (level < 0 || level > 15 || !led_present())
        return 0;
    outp(LED_PORT, 4);
    outp(LED_PORT, level);
    return 1;
}

int svc_env_get(const char *key, char *value, int capacity)
{
    unsigned char req[17];
    int n, k = strlen(key);
    if (k < 1 || k > 16 || capacity < 1) return -1;
    req[0] = k; memcpy(req + 1, key, k);
    n = svc_operation_send(SERVICE_GROUP_ENVIRONMENT, 2, req, k + 1, value, capacity - 1);
    if (n < 0) { value[0] = 0; return n; }
    value[n] = 0; return n;
}

int svc_env_set(const char *key, const char *value)
{
    unsigned key_length = strlen(key), value_length = strlen(value);
    int status;
    if (!key_length || key_length > 16 || value_length > 255) return -1;
    status = svc_begin_request(SERVICE_GROUP_ENVIRONMENT, key_length + value_length + 4);
    if (status < 0) return status;
    write_request_byte(3);
    write_request_byte(key_length);
    io_write_request(key, key_length);
    write_request_byte(value_length);
    write_request_byte(0);
    io_write_request(value, value_length);
    return svc_finish_response(NULL, 0);
}

int svc_models_start(void)
{
    return svc_operation_send(SERVICE_GROUP_CHAT, 6, NULL, 0, NULL, 0);
}

int svc_models_poll_buffer(char *buffer, int capacity, int *truncated)
{
    int n, state;
    if (!buffer || capacity < 3 || !truncated) return -1;
    *truncated = 0;
    n = svc_operation_send(SERVICE_GROUP_CHAT, 7, NULL, 0, buffer, capacity);
    if (n < 2) {
        buffer[0] = 0;
        return n < 0 ? n : -19;
    }
    state = (unsigned char)buffer[0];
    *truncated = (unsigned char)buffer[1];
    n -= 2;
    memmove(buffer, buffer + 2, n);
    buffer[n] = 0;
    return state;
}

int svc_models_poll(char *text, int capacity, int *truncated)
{
    static unsigned char response[1042];
    int n, state;
    if (capacity < 1 || !text || !truncated) return -1;
    text[0] = 0; *truncated = 0;
    n = svc_operation_send(SERVICE_GROUP_CHAT, 7, NULL, 0, response, sizeof(response));
    if (n < 0) return n;
    if (n < 2 || n - 2 >= capacity) return -19;
    state = response[0]; *truncated = response[1];
    memcpy(text, response + 2, n - 2); text[n - 2] = 0;
    return state;
}

int svc_reboot(void)
{
    unsigned char confirmation = 0xa5;
    return svc_operation_send(SERVICE_GROUP_UTILITY, 2, &confirmation, 1, NULL, 0);
}

/* Banked memory (ABI 1.0). Bank code runs only under dcc: it needs the banked
 * BIOS, so native builds omit it. DXSVC_BANK_TEST adds the C code to a native
 * test that supplies its own bio_* primitives.
 */
#if defined(_DCC_) || defined(DXSVC_BANK_TEST) || defined(__INTELLISENSE__)
/* Typed bank-1 library transport. */
static unsigned char lib_table[96];
/* The BIOS request is little-endian, like the Z80 and dcc's 16-bit words. */
static union {
    unsigned char bytes[BIO_LIBRARY_REQUEST_BYTES];
    unsigned short words[BIO_LIBRARY_REQUEST_BYTES / 2];
} lib_request;
#define LIB_REQUEST_WORD(offset) lib_request.words[(offset) / 2]
static unsigned int lib_service_address;
static unsigned int lib_image_origin;
static unsigned int lib_export_limit;
static unsigned char lib_count;
static unsigned char lib_closing;
static unsigned int lib_image_bytes;
static unsigned int lib_error;
static unsigned int lib_serial;
static unsigned int lib_generation;
static unsigned int lib_pool_epoch;
static unsigned int lib_pool_resets;
static unsigned int lib_workspace;

static union {
    char signature[LIB_SIGNATURE_MAX + 1];
    unsigned char frame[LIB_FRAME_MAX + 16];
    struct {
        unsigned short bytes;
        unsigned char data[LIB_FRAME_MAX + 14];
    } call;
} lib_scratch;

/* Named arrays get their own strip blocks; anonymous string literals would stay
 * linked into every application.
 */
static const char lib_extension[] = "LIB";
static const char lib_hook_signature[] = "u16()";
static const char lib_load_hook[] = "ONLOAD";
static const char lib_unload_hook[] = "ONUNLOAD";

static unsigned int lib_fail(unsigned int error)
{
    lib_error = error;
    return 0;
}

static unsigned int lib_word_at(const unsigned char *p)
{
    return p[0] | ((unsigned int)p[1] << 8);
}

static void lib_begin_request(unsigned int action)
{
    memset(&lib_request, 0, sizeof(lib_request));
    LIB_REQUEST_WORD(0) = sizeof(lib_request);
    LIB_REQUEST_WORD(2) = 1;
    LIB_REQUEST_WORD(4) = action;
}

/* Map a rejected library request to its LIB_* reason. */
static unsigned int lib_accepted(unsigned int result)
{
    static const unsigned char reasons[] = {
        LIB_ABI, LIB_ABI, LIB_ARGUMENT, LIB_ARGUMENT, LIB_MEMORY, LIB_ABI,
        LIB_DISPATCH, LIB_FORMAT, LIB_IO, LIB_STALE, LIB_EXHAUSTED
    };
    if (result)
        return 1;
    result = bio_last_error();
    lib_error = result < sizeof(reasons) ? reasons[result] : LIB_ABI;
    return 0;
}

static unsigned int lib_service(void)
{
    return lib_accepted(bio_control_library(lib_service_address, lib_request.bytes));
}

static unsigned int lib_query(void)
{
    lib_begin_request(BIO_LIBRARY_QUERY);
    return lib_service();
}

/* RESET may have reassigned the workspace address to another owner. */
static unsigned int lib_current_pool(void)
{
    if (!lib_query())
        return 0;
    if (LIB_REQUEST_WORD(30) != lib_pool_epoch)
    {
        lib_workspace = 0;
        return lib_fail(LIB_STALE);
    }
    return 1;
}

static unsigned int lib_live(void)
{
    if (!lib_current_pool())
        return 0;
    if (!LIB_REQUEST_WORD(16) || LIB_REQUEST_WORD(8) != lib_generation)
        return lib_fail(LIB_STALE);
    return 1;
}

static unsigned int lib_release_workspace(void)
{
    if (!lib_workspace)
        return 1;
    if (!lib_current_pool())
        return 0;
    if (!bio_free(lib_workspace))
        return lib_fail(LIB_CLEANUP);
    lib_workspace = 0;
    return 1;
}

static unsigned char lib_upper(unsigned char c)
{
    return c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
}

void lib_set_error(unsigned int error)
{
    lib_error = error;
}

unsigned int lib_last_error(void)
{
    return lib_error;
}

/* Callers may hold pool leases only while the library session is current. */
unsigned int lib_check(void)
{
    lib_error = LIB_OK;
    if (!lib_count || !lib_workspace)
        return lib_fail(LIB_ARGUMENT);
    return lib_live();
}

unsigned int lib_export_count(void)
{
    return lib_count;
}

static int lib_find(const char *name)
{
    unsigned char key[8];
    unsigned int i, length;
    if (!name)
        return -1;
    length = strlen(name);
    if (!length || length > 8)
        return -1;
    memset(key, 0, sizeof(key));
    for (i = 0; i < length; ++i)
        key[i] = lib_upper(name[i]);
    for (i = 0; i < lib_count; ++i)
        if (!memcmp(key, lib_table + i * 12, 8))
            return (int)i;
    return -1;
}

unsigned int lib_export_name(unsigned int index, char *name)
{
    lib_error = LIB_OK;
    if (!lib_count || !name || index >= lib_count)
        return lib_fail(LIB_ARGUMENT);
    memcpy(name, lib_table + index * 12, 8);
    name[8] = 0;
    return 1;
}

static unsigned int lib_read_signature(unsigned int index, char *signature,
                                       unsigned int capacity)
{
    unsigned char block[16];
    unsigned int offset, i;
    offset = lib_word_at(lib_table + index * 12 + 10);
    for (;;)
    {
        /* Transfers are rounded to BIOS bursts; inspect only image bytes. */
        if (offset < lib_image_bytes &&
            !bio_read(lib_image_origin + offset, block, sizeof(block)))
            return lib_fail(LIB_IO);
        for (i = 0; i < sizeof(block); ++i)
        {
            if (offset++ >= lib_image_bytes || !capacity--)
                return lib_fail(LIB_BOUNDS);
            if (!(*signature++ = (char)block[i]))
                return 1;
        }
    }
}

unsigned int lib_export_signature(unsigned int index, char *signature, unsigned int capacity)
{
    lib_error = LIB_OK;
    if (!lib_count || !signature || index >= lib_count ||
        !capacity || capacity > LIB_SIGNATURE_MAX + 1)
        return lib_fail(LIB_ARGUMENT);
    return lib_read_signature(index, signature, capacity);
}

/* Success leaves lib_error unchanged, preserving the caller's reason. */
static unsigned int lib_invalidate(void)
{
    unsigned int result;
    lib_count = 0;
    lib_begin_request(BIO_LIBRARY_INVALIDATE);
    result = lib_service();
    if (!lib_release_workspace() || !result)
        return lib_fail(LIB_CLEANUP);
    return 1;
}

static unsigned int lib_prepare(const char *signature, void *frame,
                                unsigned int bytes)
{
    lib_error = LIB_OK;
    if (!lib_count || !signature || !frame)
        return lib_fail(LIB_ARGUMENT);
    /* RESET may have reassigned the frame's address to another owner. The
     * SDK counts its resets in bank 0, so this check stays in bank 0; the
     * resident dispatcher validates generation and epoch. */
    if (bio_pool_resets != lib_pool_resets)
        lib_workspace = 0;
    if (!lib_workspace)
        return lib_fail(LIB_STALE);
    if (!bytes || bytes > LIB_FRAME_MAX)
        return lib_fail(LIB_BOUNDS);
    if (lib_serial >= 65534U && (!lib_closing || lib_serial == 65535U))
        return lib_fail(LIB_EXHAUSTED);
    return 1;
}

static unsigned int lib_resolve(const char *name, const char *signature)
{
    int index = lib_find(name);
    if (index < 0)
        lib_error = LIB_ARGUMENT;
    else if (!lib_read_signature((unsigned int)index, lib_scratch.signature, sizeof(lib_scratch.signature)))
        return 0;
    else if (strcmp(lib_scratch.signature, signature))
        lib_error = LIB_SIGNATURE;
    else
        return (unsigned int)index + 1;
    return 0;
}

static unsigned int lib_invoke(unsigned int index, void *frame, unsigned int bytes)
{
    unsigned int size = (bytes + 17U) & 0xFFF0U;
    ++lib_serial;
    lib_begin_request(BIO_LIBRARY_INVOKE);
    LIB_REQUEST_WORD(8) = lib_generation;
    LIB_REQUEST_WORD(10) = index - 1;
    LIB_REQUEST_WORD(12) = lib_workspace;
    LIB_REQUEST_WORD(14) = lib_serial;
    LIB_REQUEST_WORD(30) = lib_pool_epoch;
    memset(&lib_scratch, 0, size);
    lib_scratch.call.bytes = bytes;
    memcpy(lib_scratch.call.data, frame, bytes);
    if (!bio_write(lib_workspace, lib_scratch.frame, size))
        return lib_fail(LIB_IO);
    /* CALL results return in the frame; its status returns from the gateway. */
    if (!lib_accepted(bio_invoke_library(lib_service_address, lib_request.bytes)))
        return 0;
    if (!bio_read(lib_workspace, lib_scratch.frame, size))
        return lib_fail(LIB_IO);
    memcpy(frame, lib_scratch.call.data, bytes);
    return 1;
}

unsigned int lib_call_bound(lib_binding_t *binding, const char *name,
                            const char *signature, void *frame,
                            unsigned int bytes)
{
    if (!binding || !name)
        return lib_fail(LIB_ARGUMENT);
    if (!lib_prepare(signature, frame, bytes))
        return 0;
    if (!binding->index || binding->generation != lib_generation)
    {
        binding->index = lib_resolve(name, signature);
        binding->generation = lib_generation;
        if (!binding->index)
            return 0;
    }
    if (binding->index > lib_count)
        return lib_fail(LIB_ARGUMENT);
    return lib_invoke(binding->index, frame, bytes);
}

unsigned int lib_call(const char *name, const char *signature, void *frame,
                      unsigned int bytes)
{
    lib_binding_t binding;
    binding.index = 0;
    return lib_call_bound(&binding, name, signature, frame, bytes);
}

static unsigned int lib_lifecycle(const char *name)
{
    unsigned short result = 0;
    if (lib_find(name) < 0)
        return 1;
    if (!lib_call(name, lib_hook_signature, &result, sizeof(result)))
        return 0;
    if (result != 1)
        return lib_fail(LIB_LIFECYCLE);
    return 1;
}

/* Build the LOAD FCB in the idle transfer scratch. */
static unsigned int lib_make_fcb(const char *filename)
{
    static const char *p;
    const char *suffix;
    unsigned char *name;
    unsigned char c;
    if (!filename)
        return 0;
    p = filename;
    memset(lib_scratch.frame, 0, 48);
    memset(lib_scratch.frame + 1, ' ', 8);
    memcpy(lib_scratch.frame + 9, lib_extension, 3);
    if (p[0] && p[1] == ':')
    {
        c = (unsigned char)(lib_upper(p[0]) - 'A');
        if (c > 3)
            return 0;
        lib_scratch.frame[0] = c + 1;
        p += 2;
    }
    name = lib_scratch.frame + 1;
    while ((c = lib_upper(*p)) != 0 && c != '.')
    {
        if (name == lib_scratch.frame + 9 || !((unsigned char)(c - 'A') < 26 ||
            (unsigned char)(c - '0') < 10 || c == '_'))
            return 0;
        *name++ = c;
        ++p;
    }
    if (name == lib_scratch.frame + 1)
        return 0;
    if (c == '.')
    {
        for (suffix = lib_extension; *suffix; ++suffix)
            if (lib_upper(*++p) != (unsigned char)*suffix)
                return 0;
        if (p[1])
            return 0;
    }
    return 1;
}

unsigned int lib_open(const char *filename)
{
    lib_error = LIB_OK;
    if (lib_count || lib_workspace || !lib_make_fcb(filename))
        return lib_fail(LIB_ARGUMENT);
    /* The export table is unused until LOAD, so it holds the BIOS record. */
#define capabilities (*(bio_info_t *)lib_table)
    if (!bio_query(&capabilities))
        return lib_fail(LIB_ABI);
    lib_service_address = capabilities.library_request;
    lib_image_origin = capabilities.image_origin;
    lib_export_limit = capabilities.export_count;
#undef capabilities
    if (!lib_query())
        return 0;
    lib_pool_epoch = LIB_REQUEST_WORD(30);
    lib_pool_resets = bio_pool_resets;
    lib_workspace = bio_alloc(LIB_FRAME_MAX + 16);
    if (!lib_workspace)
        return lib_fail(LIB_MEMORY);
    if (!bio_write(lib_workspace, lib_scratch.frame, 48))
        return lib_fail(lib_release_workspace() ? LIB_IO : LIB_CLEANUP);
    lib_begin_request(BIO_LIBRARY_LOAD);
    LIB_REQUEST_WORD(12) = lib_workspace;
    if (!lib_service())
        goto failed;
    lib_generation = LIB_REQUEST_WORD(8);
    lib_image_bytes = LIB_REQUEST_WORD(22);
    if (!LIB_REQUEST_WORD(16) || !LIB_REQUEST_WORD(18) ||
        LIB_REQUEST_WORD(18) > lib_export_limit ||
        LIB_REQUEST_WORD(20) != 12 ||
        !lib_image_bytes)
        lib_error = LIB_FORMAT;
    else if (!bio_read(LIB_REQUEST_WORD(24), lib_table, sizeof(lib_table)))
        lib_error = LIB_IO;
    else
    {
        lib_count = (unsigned char)LIB_REQUEST_WORD(18);
        if (lib_lifecycle(lib_load_hook))
            return 1;
    }
failed:
    lib_invalidate();
    return 0;
}

unsigned int lib_close(void)
{
    unsigned int result;
    lib_error = LIB_OK;
    if (!lib_count && !lib_workspace)
        return lib_fail(LIB_ARGUMENT);
    if (!lib_count)
        return lib_invalidate();
    if (!lib_live())
    {
        if (lib_error != LIB_STALE)
            return 0;
        if (LIB_REQUEST_WORD(8) == lib_generation)
            lib_invalidate();
        else
        {
            lib_count = 0;
            if (!lib_release_workspace())
                lib_error = LIB_CLEANUP;
        }
        return 0;
    }
    lib_closing = 1;
    result = lib_lifecycle(lib_unload_hook);
    lib_closing = 0;
    return lib_invalidate() && result;
}
#endif

#if defined(_DCC_) || defined(__INTELLISENSE__)
/* Checked shared pool: C800h..DDFFh (5,632 bytes) in 256-byte extents below the
 * resident BDOS, loader and allocator. Every bank call shares io_bank_status;
 * assembly needs external symbols for it and for the reset count.
 */
unsigned int io_bank_status;
unsigned int bio_pool_resets;

unsigned int bnk_last_error(void)
{
    return io_bank_status;
}

int bnk_reset(void)
{
    return bio_reset();
}

bnk_handle_t bnk_alloc(unsigned int bytes)
{
    unsigned int handle;
    if (!bytes || bytes > BIO_HEAP_BYTES)
    {
        io_bank_status = BIO_ARGUMENT;
        return 0;
    }
    handle = bio_alloc(bytes);
    return handle;
}

unsigned int bnk_size(bnk_handle_t handle)
{
    unsigned int bytes;
    if (!handle || (handle & (BIO_EXTENT_BYTES - 1U)))
    {
        io_bank_status = BIO_HANDLE;
        return 0;
    }
    bytes = bio_size(handle);
    return bytes;
}

unsigned int bnk_available(void)
{
    return bio_available();
}

int bnk_free(bnk_handle_t handle)
{
    if (!handle)
    {
        io_bank_status = BIO_OK;
        return 1;
    }
    return bio_free(handle);
}

/* The BIOS checked entries look up the live extent on every call, so no
 * cached bounds can survive free/reset. A valid handle is 256-byte aligned:
 * its page selects the extent and handle+offset is the bank-1 address.
 * Stack on entry to _io_transfer_checked: ret, handle, offset, buffer, bytes;
 * A=direction.
 */
#if defined(_DCC_) && !defined(__INTELLISENSE__) && !defined(__clang__)
#asm
;@dcc.lto begin _bnk_read
	public _bnk_read
_bnk_read:
	xor a
	jp _io_transfer_checked
;@dcc.lto end _bnk_read
;@dcc.lto begin _bnk_write
	public _bnk_write
_bnk_write:
	ld a,1
	jp _io_transfer_checked
;@dcc.lto end _bnk_write
;@dcc.lto begin _io_transfer_checked
	public _io_transfer_checked
_io_transfer_checked:
	push af
	ld hl,4
	add hl,sp
	ld a,(hl)
	or a
	jr nz,CHECKED_HANDLE
	inc hl
	ld b,(hl)
	inc hl
	ld e,(hl)
	inc hl
	ld a,(hl)
	add a,b
	jr c,CHECKED_ARGUMENT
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
	jr nz,CHECKED_WRITE
	ex af,af'
	call 0f806h
	jr CHECKED_RESULT
CHECKED_WRITE:
	ex af,af'
	call 0f809h
CHECKED_RESULT:
	ld l,a
	ld h,0
	ld (_io_bank_status),hl
	ld l,h
	ret c
	inc l
	ret
CHECKED_HANDLE:
	ld hl,3
	jr CHECKED_STATUS
CHECKED_ARGUMENT:
	ld hl,2
CHECKED_STATUS:
	ld (_io_bank_status),hl
	ld hl,0
	pop af
	ret
;@dcc.lto end _io_transfer_checked
#endasm
#endif

/* dcc stack ABI to the public BIOS register ABI. IX/IY survive; HL follows each
 * BIOS operation. No port or private workspace addresses belong here.
 */
#if defined(_DCC_) && !defined(__INTELLISENSE__) && !defined(__clang__)
#asm
;@dcc.lto begin _bio_size
	public _bio_size
_bio_size:
	ld hl,2
	add hl,sp
	ld e,(hl)
	inc hl
	ld d,(hl)
	ex de,hl
	ld e,2
	call 0ff10h
	jp _io_capture_status
;@dcc.lto end _bio_size
;@dcc.lto begin _dx_freebytes
	public _dx_freebytes
_dx_freebytes:
	ld e,3
	call 0ff10h
	jp _io_capture_status
;@dcc.lto end _dx_freebytes
;@dcc.lto begin _dx_wipepool
	public _dx_wipepool
_dx_wipepool:
	ld e,4
	call 0ff10h
	ld a,h
	or l
	jp z,_io_capture_status
	push hl
	ld hl,(_bio_pool_resets)
	inc hl
	ld (_bio_pool_resets),hl
	pop hl
	jp _io_capture_status
;@dcc.lto end _dx_wipepool

; E=5: ordinary DCC C function entry at code+IX. IY is copied to the
; selected bank-1 stack as the function's one pointer argument.
;@dcc.lto begin _bio_call
	public _bio_call
_bio_call:
	push ix
	push iy
	ld ix,0
	add ix,sp
	ld e,(ix+6)
	ld d,(ix+7)
	ld c,(ix+8)
	ld b,(ix+9)
	ld l,(ix+10)
	ld h,(ix+11)
	push hl
	ld l,(ix+12)
	ld h,(ix+13)
	push hl
	pop iy
	pop ix
	ex de,hl
	ld e,5
	call 0ff10h
	call _io_capture_status
	pop iy
	pop ix
	ret
;@dcc.lto end _bio_call

;@dcc.lto begin _bio_free
	public _bio_free
_bio_free:
	ld hl,2
	add hl,sp
	ld e,(hl)
	inc hl
	ld d,(hl)
	ex de,hl
	ld e,1
	call 0ff10h
	jp _io_capture_status
;@dcc.lto end _bio_free
;@dcc.lto begin _bio_alloc
	public _bio_alloc
_bio_alloc:
	ld hl,2
	add hl,sp
	ld e,(hl)
	inc hl
	ld d,(hl)
	ex de,hl
	ld e,0
	call 0ff10h
	jp _io_capture_status
;@dcc.lto end _bio_alloc
;@dcc.lto begin _bio_version
	public _bio_version
_bio_version:
	call 0ff06h
	ret
;@dcc.lto end _bio_version
;@dcc.lto begin _bio_read
	public _bio_read
_bio_read:
	push ix
	ld ix,0
	add ix,sp
	ld e,(ix+4)
	ld d,(ix+5)
	ld l,(ix+6)
	ld h,(ix+7)
	ld c,(ix+8)
	ld b,(ix+9)
	call 0ff00h
	ld (_io_bank_status),a
	ld hl,0
	jr c,READ_BANK_END
	inc l
READ_BANK_END:
	pop ix
	ret
;@dcc.lto end _bio_read
;@dcc.lto begin _bio_write
	public _bio_write
_bio_write:
	push ix
	ld ix,0
	add ix,sp
	ld e,(ix+4)
	ld d,(ix+5)
	ld l,(ix+6)
	ld h,(ix+7)
	ld c,(ix+8)
	ld b,(ix+9)
	call 0ff03h
	ld (_io_bank_status),a
	ld hl,0
	jr c,WRITE_BANK_END
	inc l
WRITE_BANK_END:
	pop ix
	ret
;@dcc.lto end _bio_write
;@dcc.lto begin _io_capture_status
	public _io_capture_status
_io_capture_status:
	ld a,h
	or l
	jr z,CAPTURE_ERROR
	push hl
	ld hl,0
	jr CAPTURE_STORE
CAPTURE_ERROR:
	push hl
	ld e,9
	call 0ff10h
CAPTURE_STORE:
	ld (_io_bank_status),hl
	pop hl
	ret
;@dcc.lto end _io_capture_status
;@dcc.lto begin _bio_last_error
	public _bio_last_error
_bio_last_error:
	ld hl,(_io_bank_status)
	ret
;@dcc.lto end _bio_last_error
;@dcc.lto begin _bio_query
	public _bio_query
_bio_query:
	push ix
	ld ix,0
	add ix,sp
	ld e,7
	call 0ff10h
	ld a,h
	or l
	jr z,QUERY_ERROR
	ex de,hl
	ld l,(ix+4)
	ld h,(ix+5)
	ld bc,48
	call 0ff00h
	ld (_io_bank_status),a
	ld hl,0
	jr c,QUERY_END
	inc l
QUERY_END:
	pop ix
	ret
QUERY_ERROR:
	call _io_capture_status
	jr QUERY_END
;@dcc.lto end _bio_query
;@dcc.lto begin _dx_controllib
	public _dx_controllib
_dx_controllib:
	ld a,1
	jp _io_submit_request
;@dcc.lto end _dx_controllib
;@dcc.lto begin _bio_invoke_library
	public _bio_invoke_library
_bio_invoke_library:
	xor a
	jp _io_submit_request
;@dcc.lto end _bio_invoke_library
; Stack on entry: ret, request address, request. A is nonzero to read the
; record back after the service returns its status in HL.
;@dcc.lto begin _io_submit_request
	public _io_submit_request
_io_submit_request:
	push ix
	push iy
	push af
	ld ix,0
	add ix,sp
	ld e,(ix+8)
	ld d,(ix+9)
	ld l,(ix+10)
	ld h,(ix+11)
	ld bc,32
	call 0ff03h
	jr c,SUBMIT_IO
	ld l,(ix+8)
	ld h,(ix+9)
	ld e,8
	call 0ff10h
	ld a,(ix+1)
	or a
	jr z,SUBMIT_STATUS
	push hl
	ld e,(ix+8)
	ld d,(ix+9)
	ld l,(ix+10)
	ld h,(ix+11)
	ld bc,32
	call 0ff00h
	pop hl
	jr c,SUBMIT_IO
SUBMIT_STATUS:
	ld (_io_bank_status),hl
	ld a,h
	or l
	ld hl,0
	jr nz,SUBMIT_END
	inc l
	jr SUBMIT_END
SUBMIT_IO:
	ld hl,8
	ld (_io_bank_status),hl
	ld hl,0
SUBMIT_END:
	pop af
	pop iy
	pop ix
	ret
;@dcc.lto end _io_submit_request
;@dcc.lto begin _dx_inbytes
	public _dx_inbytes
_dx_inbytes:
	push ix
	ld ix,0
	add ix,sp
	ld e,(ix+4)
	ld d,(ix+5)
	ld l,(ix+6)
	ld h,(ix+7)
	ld c,(ix+8)
	ld b,(ix+9)
	call 0f800h
	ld (_io_bank_status),a
	ld hl,0
	jr c,READ_BYTES_END
	inc l
READ_BYTES_END:
	pop ix
	ret
;@dcc.lto end _dx_inbytes
;@dcc.lto begin _dx_outbytes
	public _dx_outbytes
_dx_outbytes:
	push ix
	ld ix,0
	add ix,sp
	ld e,(ix+4)
	ld d,(ix+5)
	ld l,(ix+6)
	ld h,(ix+7)
	ld c,(ix+8)
	ld b,(ix+9)
	call 0f803h
	ld (_io_bank_status),a
	ld hl,0
	jr c,WRITE_BYTES_END
	inc l
WRITE_BYTES_END:
	pop ix
	ret
;@dcc.lto end _dx_outbytes
#endasm
#endif
#endif
