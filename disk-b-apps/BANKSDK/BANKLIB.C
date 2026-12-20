#include <string.h>
#include "BIOSBANK.H"
#include "BANKLIB.H"

static unsigned char table[96];
/* The BIOS request is little-endian, like the Z80 and dcc's 16-bit words. */
static union {
    unsigned char bytes[BANK_LIBRARY_REQUEST_BYTES];
    unsigned short words[BANK_LIBRARY_REQUEST_BYTES / 2];
} request;
#define REQUEST_WORD(offset) request.words[(offset) / 2]
static unsigned int library_request;
static unsigned int image_origin;
static unsigned int export_limit;
static unsigned char count;
static unsigned char closing;
static unsigned int image_bytes;
static unsigned int error_code;
static unsigned int serial;
static unsigned int generation;
static unsigned int pool_epoch;
static unsigned int pool_resets;
static unsigned int workspace;

static union {
    char signature[BL_SIGNATURE_MAX + 1];
    unsigned char frame[BL_FRAME_MAX + 16];
    struct {
        unsigned short bytes;
        unsigned char data[BL_FRAME_MAX + 14];
    } call;
} scratch;

static unsigned int fail(unsigned int error)
{
    error_code = error;
    return 0;
}

static unsigned int word_at(const unsigned char *p)
{
    return p[0] | ((unsigned int)p[1] << 8);
}

static void begin_request(unsigned int action)
{
    memset(&request, 0, sizeof(request));
    REQUEST_WORD(0) = sizeof(request);
    REQUEST_WORD(2) = 1;
    REQUEST_WORD(4) = action;
}

/* Map a rejected library request to its BL_* reason. */
static unsigned int accepted(unsigned int result)
{
    static const unsigned char reasons[] = {
        BL_ABI, BL_ABI, BL_ARGUMENT, BL_ARGUMENT, BL_MEMORY, BL_ABI,
        BL_DISPATCH, BL_FORMAT, BL_IO, BL_STALE, BL_EXHAUSTED
    };
    if (result)
        return 1;
    result = bank_bios_last_error();
    error_code = result < sizeof(reasons) ? reasons[result] : BL_ABI;
    return 0;
}

static unsigned int service(void)
{
    return accepted(bank_bios_library_control(library_request, request.bytes));
}

static unsigned int query(void)
{
    begin_request(BANK_LIBRARY_QUERY);
    return service();
}

/* RESET may have reassigned the workspace address to another owner. */
static unsigned int current_pool(void)
{
    if (!query())
        return 0;
    if (REQUEST_WORD(30) != pool_epoch)
    {
        workspace = 0;
        return fail(BL_STALE);
    }
    return 1;
}

static unsigned int live(void)
{
    if (!current_pool())
        return 0;
    if (!REQUEST_WORD(16) || REQUEST_WORD(8) != generation)
        return fail(BL_STALE);
    return 1;
}

static unsigned int release_workspace(void)
{
    if (!workspace)
        return 1;
    if (!current_pool())
        return 0;
    if (!bank_bios_free(workspace))
        return fail(BL_CLEANUP);
    workspace = 0;
    return 1;
}

static unsigned char upper(unsigned char c)
{
    return c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
}

void bank_library_set_error(unsigned int error)
{
    error_code = error;
}

unsigned int bank_library_last_error(void)
{
    return error_code;
}

/* Callers may hold pool leases only while the library session is current. */
unsigned int bank_library_check(void)
{
    error_code = BL_OK;
    if (!count || !workspace)
        return fail(BL_ARGUMENT);
    return live();
}

unsigned int bank_library_export_count(void)
{
    return count;
}

static int find(const char *name)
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
        key[i] = upper(name[i]);
    for (i = 0; i < count; ++i)
        if (!memcmp(key, table + i * 12, 8))
            return (int)i;
    return -1;
}

unsigned int bank_library_export_name(unsigned int index, char *name)
{
    error_code = BL_OK;
    if (!count || !name || index >= count)
        return fail(BL_ARGUMENT);
    memcpy(name, table + index * 12, 8);
    name[8] = 0;
    return 1;
}

static unsigned int read_signature(unsigned int index, char *signature,
                                   unsigned int capacity)
{
    unsigned char block[16];
    unsigned int offset, i;
    offset = word_at(table + index * 12 + 10);
    for (;;)
    {
        /* Transfers are rounded to BIOS bursts; inspect only image bytes. */
        if (offset < image_bytes &&
            !bank_bios_read(image_origin + offset, block, sizeof(block)))
            return fail(BL_IO);
        for (i = 0; i < sizeof(block); ++i)
        {
            if (offset++ >= image_bytes || !capacity--)
                return fail(BL_BOUNDS);
            if (!(*signature++ = (char)block[i]))
                return 1;
        }
    }
}

unsigned int bank_library_export_signature(unsigned int index, char *signature, unsigned int capacity)
{
    error_code = BL_OK;
    if (!count || !signature || index >= count ||
        !capacity || capacity > BL_SIGNATURE_MAX + 1)
        return fail(BL_ARGUMENT);
    return read_signature(index, signature, capacity);
}

/* Success leaves error_code unchanged, preserving the caller's reason. */
static unsigned int invalidate(void)
{
    unsigned int result;
    count = 0;
    begin_request(BANK_LIBRARY_INVALIDATE);
    result = service();
    if (!release_workspace() || !result)
        return fail(BL_CLEANUP);
    return 1;
}

static unsigned int prepare(const char *signature, void *frame,
                            unsigned int bytes)
{
    error_code = BL_OK;
    if (!count || !signature || !frame)
        return fail(BL_ARGUMENT);
    /* RESET may have reassigned the frame's address to another owner. The
     * SDK counts its resets in bank 0, so this check stays in bank 0; the
     * resident dispatcher validates generation and epoch. */
    if (bank_bios_reset_count != pool_resets)
        workspace = 0;
    if (!workspace)
        return fail(BL_STALE);
    if (!bytes || bytes > BL_FRAME_MAX)
        return fail(BL_BOUNDS);
    if (serial >= 65534U && (!closing || serial == 65535U))
        return fail(BL_EXHAUSTED);
    return 1;
}

static unsigned int resolve(const char *name, const char *signature)
{
    int index = find(name);
    if (index < 0)
        error_code = BL_ARGUMENT;
    else if (!read_signature((unsigned int)index, scratch.signature, sizeof(scratch.signature)))
        return 0;
    else if (strcmp(scratch.signature, signature))
        error_code = BL_SIGNATURE;
    else
        return (unsigned int)index + 1;
    return 0;
}

static unsigned int invoke(unsigned int index, void *frame, unsigned int bytes)
{
    unsigned int size = (bytes + 17U) & 0xFFF0U;
    ++serial;
    begin_request(BANK_LIBRARY_INVOKE);
    REQUEST_WORD(8) = generation;
    REQUEST_WORD(10) = index - 1;
    REQUEST_WORD(12) = workspace;
    REQUEST_WORD(14) = serial;
    REQUEST_WORD(30) = pool_epoch;
    memset(&scratch, 0, size);
    scratch.call.bytes = bytes;
    memcpy(scratch.call.data, frame, bytes);
    if (!bank_bios_write(workspace, scratch.frame, size))
        return fail(BL_IO);
    /* CALL results return in the frame; its status returns from the gateway. */
    if (!accepted(bank_bios_library_invoke(library_request, request.bytes)))
        return 0;
    if (!bank_bios_read(workspace, scratch.frame, size))
        return fail(BL_IO);
    memcpy(frame, scratch.call.data, bytes);
    return 1;
}

unsigned int bank_library_call_bound(bank_library_binding_t *binding,
                                     const char *name, const char *signature,
                                     void *frame, unsigned int bytes)
{
    if (!binding || !name)
        return fail(BL_ARGUMENT);
    if (!prepare(signature, frame, bytes))
        return 0;
    if (!binding->index || binding->generation != generation)
    {
        binding->index = resolve(name, signature);
        binding->generation = generation;
        if (!binding->index)
            return 0;
    }
    if (binding->index > count)
        return fail(BL_ARGUMENT);
    return invoke(binding->index, frame, bytes);
}

unsigned int bank_library_call(const char *name, const char *signature,
                               void *frame, unsigned int bytes)
{
    bank_library_binding_t binding;
    binding.index = 0;
    return bank_library_call_bound(&binding, name, signature, frame, bytes);
}

static unsigned int lifecycle(const char *name)
{
    unsigned short result = 0;
    if (find(name) < 0)
        return 1;
    if (!bank_library_call(name, "u16()", &result, sizeof(result)))
        return 0;
    if (result != 1)
        return fail(BL_LIFECYCLE);
    return 1;
}

/* Build the LOAD FCB in the idle transfer scratch. */
static unsigned int make_fcb(const char *filename)
{
    static const char *p;
    const char *suffix;
    unsigned char *name;
    unsigned char c;
    if (!filename)
        return 0;
    p = filename;
    memset(scratch.frame, 0, 48);
    memset(scratch.frame + 1, ' ', 8);
    memcpy(scratch.frame + 9, "LIB", 3);
    if (p[0] && p[1] == ':')
    {
        c = (unsigned char)(upper(p[0]) - 'A');
        if (c > 3)
            return 0;
        scratch.frame[0] = c + 1;
        p += 2;
    }
    name = scratch.frame + 1;
    while ((c = upper(*p)) != 0 && c != '.')
    {
        if (name == scratch.frame + 9 || !((unsigned char)(c - 'A') < 26 ||
            (unsigned char)(c - '0') < 10 || c == '_'))
            return 0;
        *name++ = c;
        ++p;
    }
    if (name == scratch.frame + 1)
        return 0;
    if (c == '.')
    {
        for (suffix = "LIB"; *suffix; ++suffix)
            if (upper(*++p) != (unsigned char)*suffix)
                return 0;
        if (p[1])
            return 0;
    }
    return 1;
}

unsigned int bank_library_open(const char *filename)
{
    error_code = BL_OK;
    if (count || workspace || !make_fcb(filename))
        return fail(BL_ARGUMENT);
    /* The export table is unused until LOAD, so it holds the BIOS record. */
#define capabilities (*(bank_bios_info_t *)table)
    if (bank_bios_version() != BMBIOS_ABI || !bank_bios_query(&capabilities) ||
        capabilities.bytes != 48 || capabilities.revision != 1 ||
        capabilities.abi != BMBIOS_ABI ||
        (capabilities.features & BANK_BIOS_FEATURES) != BANK_BIOS_FEATURES ||
        capabilities.allocator_revision != BMBIOS_CALL_REVISION ||
        capabilities.library_request_bytes != sizeof(request) ||
        capabilities.frame_bytes != BL_FRAME_MAX ||
        capabilities.signature_bytes != BL_SIGNATURE_MAX ||
        !capabilities.export_count || capabilities.export_count > 8)
        return fail(BL_ABI);
    library_request = capabilities.library_request;
    image_origin = capabilities.image_origin;
    export_limit = capabilities.export_count;
#undef capabilities
    if (!query())
        return 0;
    pool_epoch = REQUEST_WORD(30);
    pool_resets = bank_bios_reset_count;
    workspace = bank_bios_allocate(BL_FRAME_MAX + 16);
    if (!workspace)
        return fail(BL_MEMORY);
    if (!bank_bios_write(workspace, scratch.frame, 48))
        return fail(release_workspace() ? BL_IO : BL_CLEANUP);
    begin_request(BANK_LIBRARY_LOAD);
    REQUEST_WORD(12) = workspace;
    if (!service())
        goto failed;
    generation = REQUEST_WORD(8);
    image_bytes = REQUEST_WORD(22);
    if (!REQUEST_WORD(16) || !REQUEST_WORD(18) ||
        REQUEST_WORD(18) > export_limit ||
        REQUEST_WORD(20) != 12 ||
        !image_bytes)
        error_code = BL_FORMAT;
    else if (!bank_bios_read(REQUEST_WORD(24), table, sizeof(table)))
        error_code = BL_IO;
    else
    {
        count = (unsigned char)REQUEST_WORD(18);
        if (lifecycle("ONLOAD"))
            return 1;
    }
failed:
    invalidate();
    return 0;
}

unsigned int bank_library_close(void)
{
    unsigned int result;
    error_code = BL_OK;
    if (!count && !workspace)
        return fail(BL_ARGUMENT);
    if (!count)
        return invalidate();
    if (!live())
    {
        if (error_code != BL_STALE)
            return 0;
        if (REQUEST_WORD(8) == generation)
            invalidate();
        else
        {
            count = 0;
            if (!release_workspace())
                error_code = BL_CLEANUP;
        }
        return 0;
    }
    closing = 1;
    result = lifecycle("ONUNLOAD");
    closing = 0;
    return invalidate() && result;
}
