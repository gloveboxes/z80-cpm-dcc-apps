#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

int bios(int fn, int byte);
int bdos(int fn, int value);
static int fake_file_bdos(int fn, void *arg);

#define CHECKERS_FILE_BDOS fake_file_bdos
#define main checkers_main
#include "../CHECKERS.C"
#undef main

static unsigned char output[65536], input[256];
static unsigned output_count, input_count, input_position;
static int timer_active;
static unsigned thinking_starts, thinking_polls, thinking_expire_after;
static int thinking_active;
static int speaker_present, sound_requests, progress_requests;
static unsigned random_calls;

unsigned svc_random_u16(void) { return random_calls++; }

int snd_init(void) { return speaker_present; }

int snd_fx(int priority, int effect, ...)
{
    va_list args;
    int duration;
    assert(priority == 1 && effect == SND_FX_TONE);
    va_start(args, effect);
    assert(va_arg(args, int) == 1000);
    duration = va_arg(args, int);
    va_end(args);
    if (duration == THINK_PIP_MS) ++progress_requests;
    else {
        assert(duration == 50);
        ++sound_requests;
    }
    return 1;
}

/* One-file in-memory CP/M disk for CHECKERS.SAV, with write-fault injection. */
static unsigned char disk_data[64][128], *disk_dma;
static unsigned disk_records;
static int disk_exists, disk_fail_writes;

static int fake_file_bdos(int fn, void *arg)
{
    unsigned char *fcb = arg;

    if (fn == F_DMA) {
        disk_dma = arg;
        return 0;
    }
    assert(memcmp(fcb + 1, "CHECKERSSAV", 11) == 0 && fcb[0] == 0);
    if (fn == F_OPEN || fn == F_DELETE) {
        if (!disk_exists) return 255;
        if (fn == F_DELETE) disk_exists = 0;
        fcb[32] = 0;
        return 0;
    }
    if (fn == F_MAKE) {
        assert(!disk_exists);
        disk_exists = 1;
        disk_records = fcb[32] = 0;
        return 0;
    }
    if (fn == F_CLOSE) return disk_exists ? 0 : 255;
    assert(disk_exists && disk_dma == save_record);
    if (fn == F_READ) {
        if (fcb[32] >= disk_records) return 1;
        memcpy(disk_dma, disk_data[fcb[32]++], 128);
        return 0;
    }
    assert(fn == F_WRITE);
    if (disk_fail_writes || fcb[32] >= 64) return 2;
    memcpy(disk_data[fcb[32]++], disk_dma, 128);
    if (fcb[32] > disk_records) disk_records = fcb[32];
    return 0;
}

int bios(int fn, int byte)
{
    assert(fn == 4 && output_count < sizeof(output) - 1);
    output[output_count++] = (unsigned char)byte;
    output[output_count] = 0;
    return 0;
}

int bdos(int fn, int value)
{
    assert(fn == 6 && value == 255);
    return input_position < input_count ? input[input_position++] : 0;
}

int svc_start_timer(int id, unsigned duration)
{
    if (id == 1) {
        assert(duration == 5000);
        thinking_active = 1;
        thinking_polls = 0;
        ++thinking_starts;
        return 0;
    }
    assert(id == 0 && duration == 120);
    timer_active = 3;
    return 0;
}

/* Expires after a few polls so loops waiting on a lone ESC can finish. */
int svc_timer_active(int id)
{
    if (id == 1) {
        ++thinking_polls;
        if (thinking_expire_after && thinking_polls == thinking_expire_after)
            thinking_active = 0;
        return thinking_active;
    }
    assert(id == 0);
    if (timer_active) --timer_active;
    return timer_active != 0;
}

static void reset_output(void)
{
    console_flush();
    output_count = 0;
    output[0] = 0;
}

static void queue(const char *text)
{
    input_count = (unsigned)strlen(text);
    assert(input_count < sizeof(input));
    memcpy(input, text, input_count);
    input_position = 0;
}

static void raw_console_tests(void)
{
    unsigned i;
    const char *expected = "\033[5;18H\033[107m$\r\n0 32767 -32768";

    cursor(5, 18);
    color(107);
    write_text("$\r\n");
    write_number(0);
    write_byte(' ');
    write_number(32767);
    write_byte(' ');
    write_number(-32768);
    assert(output_count == 0);
    console_flush();
    assert(strcmp((char *)output, expected) == 0);
    reset_output();
    for (i = 0; i < CONSOLE_BUFFER_SIZE - 1; ++i) write_byte('.');
    write_text("\033[31m$");
    write_number(-32768);
    console_flush();
    assert(output_count == CONSOLE_BUFFER_SIZE - 1 + 12);
    assert(memcmp(output + CONSOLE_BUFFER_SIZE - 1, "\033[31m$-32768", 12) == 0);
    reset_output();
    for (i = 0; i < 256; ++i) write_byte((unsigned char)i);
    console_flush();
    console_flush();
    assert(output_count == 256);
    for (i = 0; i < 256; ++i) assert(output[i] == i);
    reset_output();
    queue("\023\004");
    start_game();
    assert(output_count > CONSOLE_BUFFER_SIZE);
    assert(input_position == 0);
    assert(read_action() == KEY_LEFT && read_action() == KEY_RIGHT);
    assert(strstr((char *)output, "CHECKERS") && strstr((char *)output, "Your turn"));
    assert(strstr((char *)output, "TAKEN YOU/CPU: 0 / 0"));
    reset_output();
    draw_board();
    console_flush();
    assert(output_count == 0);
    board[0] = 0;
    board[2] = 0;
    board[81] = 0;
    board[83] = -KING;
    reset_output();
    draw_panel();
    assert(strstr((char *)output, "TAKEN YOU/CPU: 1 / 2"));
    new_position();
    reset_output();
    puts("CHECKERS raw console and drawing-time input PASS");
}

static void keyboard_tests(void)
{
    queue("\033[A\033OB\033[C\033[D\005\030\023\004");
    assert(read_action() == 0 && read_action() == 0 && read_action() == KEY_UP);
    assert(read_action() == 0 && read_action() == 0 && read_action() == KEY_DOWN);
    assert(read_action() == 0 && read_action() == 0 && read_action() == KEY_RIGHT);
    assert(read_action() == 0 && read_action() == 0 && read_action() == KEY_LEFT);
    assert(read_action() == KEY_UP && read_action() == KEY_DOWN);
    assert(read_action() == KEY_LEFT && read_action() == KEY_RIGHT);
    queue("\033");
    assert(read_action() == 0 && read_action() == 0);
    timer_active = 0;
    assert(read_action() == KEY_ESCAPE);
    queue("q\003t\n");
    assert(read_action() == KEY_QUIT && read_action() == KEY_QUIT);
    assert(read_action() == 'T' && read_action() == 10);
    puts("CHECKERS arrows, Escape timeout and controls PASS");
}

static void thinking_tests(void)
{
    int i;

    sound_available = 1;
    queue("");
    start_thinking();
    assert(thinking_starts == 1 && progress_requests == 0);
    node_count = 0;
    nodes_until_poll = SEARCH_POLL_NODES;
    for (i = 0; i < 49; ++i) assert(!search_tick());
    assert(thinking_polls == 0 && progress_requests == 0);
    assert(!search_tick() && thinking_polls == 1 && progress_requests == 0);
    thinking_active = 0;
    for (i = 0; i < 49; ++i) assert(!search_tick() && progress_requests == 0);
    assert(!search_tick() && thinking_starts == 2 && progress_requests == 1);
    thinking_active = 0;
    for (i = 0; i < 49; ++i) assert(!search_tick() && progress_requests == 1);
    assert(!search_tick() && thinking_starts == 3 && progress_requests == 2);
    thinking_active = 0;
    queue("q");
    for (i = 0; i < 49; ++i) assert(!search_tick() && !quit_requested);
    assert(search_tick() && quit_requested && progress_requests == 2);
    quit_requested = search_stopped = 0;
    sound_available = 0;
    queue("");
    start_thinking();
    for (i = 0; i < 49; ++i) assert(!search_tick());
    assert(!search_tick() && thinking_starts == 3 && progress_requests == 2);
    puts("CHECKERS nonblocking thinking pips, rearm and abort PASS");
}

static void gameplay_tests(void)
{
    static signed char before[128];
    static unsigned char before_history[HISTORY_SIZE][POSITION_BYTES];
    Move m;
    int tip_source;

    start_game();
    assert(cursor_square == 34);
    handle_action(KEY_LEFT);
    assert(cursor_square == 33);
    handle_action(KEY_RIGHT);
    assert(cursor_square == 34);
    handle_action(' ');
    assert(selected_square == 34 && legal_targets[49] && legal_targets[51]);
    handle_action(KEY_ESCAPE);
    assert(selected_square == -1 && !quit_requested);
    handle_action(' ');
    handle_action(KEY_UP);
    handle_action(KEY_LEFT);
    handle_action(13);
    assert(board[49] == MAN && board[34] == 0 && side == BLACK);
    sound_available = 1;
    thinking_expire_after = 4;
    progress_requests = 0;
    start_thinking();
    assert(choose_move(&m, level_depth(level)));
    assert(progress_requests >= 2);
    sound_available = 0;
    play_move(&m);
    assert(side == WHITE && !game_over && !engine_failed);
    reset_output();
    memcpy(before, board, sizeof(board));
    memcpy(before_history, history, sizeof(history));
    sound_available = 1;
    sound_requests = 0;
    progress_requests = 0;
    show_tip();
    assert(progress_requests >= 2 && sound_requests == 1
           && !memchr(output, '\a', output_count));
    thinking_expire_after = 0;
    sound_available = 0;
    show_tip();
    assert(sound_requests == 1 && !memchr(output, '\a', output_count));
    assert(hint_from >= 0 && hint_to >= 0 && tip_move[0]);
    assert(memcmp(before, board, sizeof(board)) == 0);
    assert(memcmp(before_history, history, sizeof(history)) == 0);
    assert(side == WHITE && selected_square == -1);
    tip_source = hint_from;
    handle_action(' ');
    assert(selected_square == tip_source);

    /* Crowning through the UI promotes on the far rank. */
    new_position();
    memset(board, 0, sizeof(board));
    board[96] = MAN;
    board[17] = -MAN;
    side = WHITE;
    halfclock = 0;
    history_count = 0;
    record_position();
    game_over = 0;
    cursor_square = 96;
    clear_selection();
    finish_turn();
    handle_action(' ');
    handle_action(KEY_UP);
    handle_action(KEY_RIGHT);
    handle_action(' ');
    assert(board[113] == KING && board[96] == 0 && side == BLACK);
    assert(!game_over && generate_moves(0) > 0);

    /* Both king loops end at the source. Choose the left-hand route one
       landing at a time; the board remains unchanged until the last jump. */
    memset(board, 0, sizeof(board));
    board[34] = KING;
    board[49] = board[51] = board[81] = board[83] = -MAN;
    board[119] = -KING;
    side = WHITE;
    halfclock = 0;
    eval_white = evaluate_white();
    history_count = 0;
    record_position();
    game_over = 0;
    clear_selection();
    cursor_square = 34;
    human_select();
    assert(legal_targets[64] && legal_targets[68]);
    cursor_square = 64;
    human_select();
    assert(board[34] == KING && board[49] == -MAN && legal_targets[98]);
    cursor_square = 98;
    human_select();
    assert(legal_targets[68]);
    cursor_square = 68;
    human_select();
    assert(legal_targets[34]);
    cursor_square = 34;
    human_select();
    assert(board[34] == KING && board[49] == 0 && board[51] == 0
           && board[81] == 0 && board[83] == 0 && side == BLACK);

    /* Two routes reach 102 but capture different sets of pieces. */
    memset(board, 0, sizeof(board));
    board[34] = KING;
    board[17] = board[36] = board[49] = board[51] = -MAN;
    board[81] = board[83] = board[85] = board[87] = board[117] = -MAN;
    side = WHITE;
    halfclock = 0;
    eval_white = evaluate_white();
    history_count = 0;
    record_position();
    game_over = 0;
    clear_selection();
    cursor_square = 34;
    human_select();
    assert(legal_targets[64] && legal_targets[68]);
    cursor_square = 68;
    human_select();
    assert(legal_targets[102]);
    cursor_square = 102;
    human_select();
    assert(board[102] == KING && board[51] == 0 && board[85] == 0
           && board[49] == -MAN && board[81] == -MAN && board[83] == -MAN);

    handle_action('N');
    assert(side == WHITE && board[34] == MAN && !game_over);
    handle_action('3');
    assert(level == 3);
    memcpy(before, board, sizeof(board));
    reset_output();
    cursor_square = 34;
    human_select();
    assert(selected_square == 34 && legal_targets[49]);
    queue("q");
    show_tip();
    assert(quit_requested && memcmp(before, board, sizeof(board)) == 0);
    assert(selected_square == -1 && !legal_targets[49]);
    reset_output();
    quit_requested = 0;
    queue("qn");
    assert(checkers_main() == 0);
    assert(strstr((char *)output,
                  "\033[0m\033[?25hThanks for playing CHECKERS!\r\n"));
    puts("CHECKERS human/CPU, tip, crowning, replay and quit PASS");
}

static void save_tests(void)
{
    static signed char saved_board[128];
    static unsigned char saved_history[HISTORY_SIZE][POSITION_BYTES];
    char saved_last[8];
    int saved_count;
    Move m;

    assert(!disk_exists && !load_game());
    start_game();
    handle_action(' ');
    handle_action(KEY_UP);
    handle_action(KEY_LEFT);
    handle_action(13);
    assert(side == BLACK && choose_move(&m, level_depth(level)));
    play_move(&m);
    handle_action('2');
    wins = 3;
    losses = 2;
    draws = 1;
    memcpy(saved_board, board, sizeof(board));
    memcpy(saved_history, history, sizeof(history));
    memcpy(saved_last, last_move, sizeof(last_move));
    saved_count = history_count;

    quit_requested = 1;
    queue("\033");
    assert(confirm_quit() == 0 && !quit_requested && !disk_exists);
    quit_requested = 1;
    queue("y");
    assert(confirm_quit() == 2 && disk_exists);
    assert(disk_records ==
           (unsigned)(SAVE_HEADER + saved_count * POSITION_BYTES + 127) / 128);

    handle_action('1');
    start_game();
    wins = losses = draws = 0;
    assert(load_game());
    assert(memcmp(board, saved_board, sizeof(board)) == 0);
    assert(eval_white == evaluate_white());
    assert(history_count == saved_count);
    assert(memcmp(history, saved_history,
                  (size_t)saved_count * POSITION_BYTES) == 0);
    assert(strcmp(last_move, saved_last) == 0);
    assert(side == WHITE && level == 2 && !game_over);
    assert(wins == 3 && losses == 2 && draws == 1);
    assert(strstr(message, "Saved game restored"));
    assert(generate_moves(0) > 0);

    disk_data[0][SAVE_BOARD + 1] = MAN;
    assert(!load_game());
    disk_data[0][SAVE_BOARD + 1] = 0;
    disk_data[0][0] = 'X';
    assert(!load_game());
    disk_data[0][0] = 'C';
    --disk_records;
    assert(!load_game());
    ++disk_records;
    assert(load_game());
    disk_data[1][SAVE_STATE + 4 - 128] ^= 1;
    assert(!load_game());
    disk_data[1][SAVE_STATE + 4 - 128] ^= 1;
    disk_data[1][SAVE_STATE + 5 - 128] = 0x80;
    assert(!load_game());
    disk_data[1][SAVE_STATE + 5 - 128] = 0;
    assert(load_game());

    disk_fail_writes = 1;
    quit_requested = 1;
    queue("y\033");
    assert(confirm_quit() == 0 && !disk_exists);
    assert(strstr((char *)output, "ERROR: could not write CHECKERS.SAV"));
    disk_fail_writes = 0;
    quit_requested = 1;
    queue("y");
    assert(confirm_quit() == 2 && disk_exists);
    quit_requested = 1;
    queue("n");
    assert(confirm_quit() == 1 && !disk_exists);
    queue("qy");
    quit_requested = 0;
    reset_output();
    assert(checkers_main() == 0 && disk_exists);
    assert(strstr((char *)output, "Game saved to CHECKERS.SAV"));
    disk_exists = 0;
    reset_output();
    puts("CHECKERS save prompt, save/restore round trip and corrupt-file rejection PASS");
}

int main(void)
{
    Move opening;
    int i, first, different = 0, expected;
    new_position();
    assert(choose_move(&opening, 4));
    expected = search_score;
    first = -1;
    randomize_root = 1;
    for (i = 0; i < 12; ++i) {
        Undo undo;
        int score;
        random_calls = (unsigned)(i * 19);
        assert(choose_move(&opening, 4) && search_score == expected);
        make_move(&opening, &undo);
        search_stopped = 0;
        node_count = 0;
        nodes_until_poll = SEARCH_POLL_NODES;
        score = -minimax(3, 1, -INFINITY_SCORE, INFINITY_SCORE);
        unmake_move(&opening, &undo);
        assert(!search_stopped && score >= expected - OPENING_TIP_MARGIN);
        if (first < 0) first = opening.from * 128 + opening.to;
        else if (first != opening.from * 128 + opening.to) different = 1;
    }
    randomize_root = 0;
    assert(different);
    raw_console_tests();
    keyboard_tests();
    thinking_tests();
    gameplay_tests();
    save_tests();
    return 0;
}
