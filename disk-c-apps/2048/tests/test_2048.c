#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

int bdos(int function, int argument);
int bios(int function, int argument);
#define main game_main
#include "../2048.C"
#undef main

static unsigned char output[8192];
static unsigned output_used;
static int keys[64];
static unsigned key_count, key_position;
static unsigned random_seq[64];
static unsigned random_count, random_pos;
static unsigned timer_starts;
static int timer_active_value;
static int last_snd_effect, last_snd_priority, snd_fx_calls;
static char env_value[32];
static int env_get_error, env_set_error, env_set_calls, env_diagnostics;

int bios(int function, int argument)
{
    assert(function == 4);
    assert(argument >= 0 && argument <= 255);
    assert(output_used < sizeof output);
    output[output_used++] = (unsigned char)argument;
    return 0;
}

int bdos(int function, int argument)
{
    assert(function == 6 && argument == 255);
    return key_position < key_count ? keys[key_position++] : 0;
}

int svc_error_output(int enabled)
{
    int previous = env_diagnostics;
    env_diagnostics = enabled;
    return previous;
}

int svc_env_get(const char *key, char *value, int capacity)
{
    size_t length;
    assert(strcmp(key, BEST_ENV_KEY) == 0 && env_diagnostics == 0);
    if (env_get_error) return env_get_error;
    length = strlen(env_value);
    if (length >= (size_t)capacity) return -19;
    memcpy(value, env_value, length + 1);
    return (int)length;
}

int svc_env_set(const char *key, const char *value)
{
    assert(strcmp(key, BEST_ENV_KEY) == 0 && env_diagnostics == 0);
    ++env_set_calls;
    if (env_set_error) return env_set_error;
    assert(strlen(value) < sizeof env_value);
    strcpy(env_value, value);
    return 0;
}

int svc_start_timer(int id, unsigned duration)
{
    assert(id == 0 && duration == 120);
    ++timer_starts;
    return 0;
}

int svc_timer_active(int id)
{
    assert(id == 0);
    return timer_active_value;
}

unsigned svc_random_u16(void)
{
    return random_pos < random_count ? random_seq[random_pos++] : 0;
}

int snd_init(void)
{
    return 1;
}

int snd_fx(int priority, int effect, ...)
{
    last_snd_priority = priority;
    last_snd_effect = effect;
    ++snd_fx_calls;
    return 1;
}

static unsigned test_random(void)
{
    return random_pos < random_count ? random_seq[random_pos++] : 0;
}

static void reset_test(void)
{
    output_used = 0;
    key_count = key_position = 0;
    random_count = random_pos = 0;
    timer_starts = 0;
    timer_active_value = 1;
    last_snd_effect = last_snd_priority = snd_fx_calls = 0;
    env_value[0] = 0;
    env_get_error = -20;
    env_set_error = env_set_calls = 0;
    env_diagnostics = 1;
    saved_best = 0;
    best_storage_ready = 0;
    memset(board, 0, CELL_COUNT);
    memset(rendered, 0, CELL_COUNT);
    score = best = 0;
    max_exp = moves = 0;
    game_over = won_announced = escape_state = quit_pending = 0;
    undo_stack.count = 0;
    undo_stack.head = 0;
    message = "Your move.";
}

static void set_random(unsigned *seq, unsigned count)
{
    memcpy(random_seq, seq, count * sizeof(random_seq[0]));
    random_count = count;
    random_pos = 0;
}

static void set_board(uint8_t *values)
{
    memcpy(board, values, CELL_COUNT);
}

static void feed_key(int ch)
{
    assert(key_count < sizeof keys / sizeof keys[0]);
    keys[key_count++] = ch;
}

static void expect_output_contains(const char *text)
{
    assert(output_used < sizeof output);
    output[output_used] = 0;
    assert(strstr((const char *)output, text) != NULL);
}

static void test_slide(void)
{
    unsigned long delta;
    unsigned max_exp = 0;

    uint8_t row1[] = {1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    set_board(row1);
    assert(game_slide(board, DIR_LEFT, &delta, &max_exp) == 1);
    assert(delta == 8u);
    assert(board[0] == 2 && board[1] == 2 && board[2] == 0 && board[3] == 0);

    uint8_t row2[] = {1, 1, 2, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    set_board(row2);
    assert(game_slide(board, DIR_LEFT, &delta, &max_exp) == 1);
    assert(delta == 12u);
    assert(board[0] == 2 && board[1] == 3 && board[2] == 0);

    uint8_t row3[] = {1, 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    set_board(row3);
    assert(game_slide(board, DIR_LEFT, &delta, &max_exp) == 1);
    assert(delta == 4u);
    assert(board[0] == 1 && board[1] == 2 && board[2] == 2 && board[3] == 0);

    uint8_t row4[] = {1, 2, 3, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    set_board(row4);
    assert(game_slide(board, DIR_LEFT, &delta, &max_exp) == 0);
    assert(delta == 0u);

    uint8_t shift[] = {0, 1, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    set_board(shift);
    assert(game_slide(board, DIR_LEFT, &delta, &max_exp) == 1);
    assert(delta == 0 && board[0] == 1 && board[1] == 2);
    assert(game_slide(board, DIR_RIGHT, &delta, &max_exp) == 1);
    assert(delta == 0 && board[2] == 1 && board[3] == 2);

    uint8_t large[] = {15, 15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    set_board(large);
    assert(game_slide(board, DIR_LEFT, &delta, &max_exp) == 1);
    assert(board[0] == 16 && delta == 65536ul);

    uint8_t column[] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
    set_board(column);
    assert(game_slide(board, DIR_DOWN, &delta, &max_exp) == 1);
    assert(delta == 4u);
    assert(board[12] == 2 && board[8] == 1 && board[4] == 0 && board[0] == 0);

    uint8_t column2[] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
    set_board(column2);
    assert(game_slide(board, DIR_UP, &delta, &max_exp) == 1);
    assert(board[0] == 2 && board[4] == 1 && board[8] == 0);
}

static void test_spawn_and_can_move(void)
{
    unsigned seq[] = {0, 1};
    set_board((uint8_t *)memset(board, 0, CELL_COUNT));
    set_random(seq, 2);
    assert(game_spawn(board, test_random) == 1);
    assert(board[0] == 1);

    unsigned seq2[] = {0, 10};
    memset(board, 0, CELL_COUNT);
    set_random(seq2, 2);
    assert(game_spawn(board, test_random) == 1);
    assert(board[0] == 2);

    uint8_t full[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 1};
    set_board(full);
    assert(game_can_move(board) == 0);

    full[15] = 15;
    set_board(full);
    assert(game_can_move(board) == 1);
}

static void test_apply_and_undo(void)
{
    unsigned seq[] = {0, 1};
    uint8_t start[] = {1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    set_board(start);
    score = 0;
    max_exp = 1;
    undo_stack.count = 0;
    set_random(seq, 2);
    assert(game_apply_move(board, DIR_LEFT, test_random, &undo_stack,
                           &score, &max_exp) == 1);
    assert(score == 4u && max_exp == 2);
    assert(board[0] == 2 && board[1] == 1);
    assert(undo_stack.count == 1);

    assert(game_undo(board, &undo_stack, &score, &max_exp) == 1);
    assert(score == 0u && max_exp == 1);
    assert(board[0] == 1 && board[1] == 1 && board[2] == 0);
    assert(game_undo(board, &undo_stack, &score, &max_exp) == 0);

    memset(board, 0, CELL_COUNT);
    board[1] = 1;
    set_random(seq, 2);
    assert(game_apply_move(board, DIR_LEFT, test_random, &undo_stack,
                           &score, &max_exp) == 1);
    assert(board[0] == 1 && board[1] == 1 && score == 0);
    assert(random_pos == 2 && undo_stack.count == 1);
    assert(game_undo(board, &undo_stack, &score, &max_exp) == 1);
    assert(board[0] == 0 && board[1] == 1);
    set_random(seq, 2);
    assert(game_apply_move(board, DIR_UP, test_random, &undo_stack,
                           &score, &max_exp) == 0);
    assert(random_pos == 0 && undo_stack.count == 0);
}

static void test_max_tracking(void)
{
    unsigned initial[] = {0, 1, 0, 0};
    unsigned spawn_four[] = {0, 0};
    reset_test();
    set_random(initial, 4);
    start_game();
    assert(max_exp == 2);
    memset(board, 0, CELL_COUNT);
    board[1] = 1;
    max_exp = 1;
    set_random(spawn_four, 2);
    assert(game_apply_move(board, DIR_LEFT, test_random, &undo_stack,
                           &score, &max_exp) == 1);
    assert(max_exp == 2);
    assert(game_undo(board, &undo_stack, &score, &max_exp) == 1);
    assert(max_exp == 1);
    set_random(initial, 4);
    start_game();
    assert(max_exp == 2 && undo_stack.count == 0 && undo_stack.head == 0);
}

static void test_ui(void)
{
    unsigned seq[] = {0, 1, 0, 2, 0, 1};
    reset_test();
    set_random(seq, 6);
    start_game();
    draw_full();
    assert(score == 0u && board[0] == 1 && board[1] == 1);
    expect_output_contains("2048");
    expect_output_contains("Score: 0");
    expect_output_contains("\033[4;3H");
    expect_output_contains("\033[26;36H");
    expect_output_contains("\033[4;51H\033[KScore: 0");
    expect_output_contains("\033[28;3H\033[KYour move.");
    expect_output_contains("HOW TO PLAY");

    output_used = 0;
    draw_panel();
    console_flush();
    assert(output_used == 0);
    handle_move(DIR_RIGHT);
    assert(score == 4u);
    assert(board[3] == 2 && board[0] == 1);
    expect_output_contains("Score: 4");

    handle_undo();
    assert(score == 0u && moves == 0);
    assert(board[0] == 1 && board[1] == 1);

    output_used = 0;
    board[0] = 17;
    draw_cell(0, 0);
    console_flush();
    const char *expected_tile =
        "\033[48;5;88;38;5;255m"
        "\033[4;3H          "
        "\033[5;3H          "
        "\033[6;3H  131072  "
        "\033[7;3H          "
        "\033[8;3H          \033[0m";
    assert(output_used == strlen(expected_tile));
    assert(memcmp(output, expected_tile, output_used) == 0);
    output_used = 0;
    board[0] = 16;
    draw_cell(0, 0);
    console_flush();
    expect_output_contains("\033[6;3H  65536   \033[7;3H");
    output_used = 0;
    board[0] = 18;
    draw_cell(0, 0);
    console_flush();
    expect_output_contains("\033[6;3H  262144  \033[7;3H");
    output_used = 0;
    message = "Short.";
    draw_panel();
    console_flush();
    expect_output_contains("\033[KShort.");

    output_used = 0;
    feed_key('?');
    assert(read_action() == '?');
    assert(handle_action('?') == 0);
    expect_output_contains("\033[28;3H\033[KArrows/HJKL/WASD");
    assert(strstr((const char *)output, "\033[2J") == NULL);
    assert(strstr((const char *)output, "Score:") == NULL);

    feed_key('r');
    assert(read_action() == 'R');
    handle_restart();
    assert(score == 0u && undo_stack.count == 0);
}

static void test_input(void)
{
    reset_test();
    feed_key('k');
    assert(read_action() == 'K');
    feed_key('A');
    assert(read_action() == 'A');
    feed_key(27);
    feed_key('[');
    feed_key('A');
    assert(read_action() == 0);
    assert(read_action() == 0);
    assert(read_action() == DIR_UP);

    reset_test();
    feed_key(27);
    assert(read_action() == 0);
    assert(timer_starts == 1);
    timer_active_value = 0;
    assert(read_action() == 27);
}

static void test_quit_confirmation(void)
{
    uint8_t before[CELL_COUNT];

    reset_test();
    board[1] = 1;
    memcpy(before, board, CELL_COUNT);
    score = 42;
    message = "No move that way.";
    feed_key('q');
    assert(handle_action(read_action()) == 0 && quit_pending);
    expect_output_contains("Quit game? Y yes, N or Esc cancel.");
    assert(handle_action('Q') == 0 && quit_pending);
    assert(handle_action(DIR_LEFT) == 0 && quit_pending);
    assert(memcmp(before, board, CELL_COUNT) == 0 && score == 42);
    feed_key('n');
    assert(handle_action(read_action()) == 0 && !quit_pending);
    assert(strcmp(message, "No move that way.") == 0);

    game_over = 1;
    message = "GAME OVER - R restart, Q quit.";
    feed_key(27);
    assert(read_action() == 0);
    timer_active_value = 0;
    assert(handle_action(read_action()) == 0 && quit_pending);
    feed_key(27);
    assert(read_action() == 0);
    assert(handle_action(read_action()) == 0 && !quit_pending);
    assert(game_over && strcmp(message, "GAME OVER - R restart, Q quit.") == 0);
    assert(handle_action('Q') == 0 && quit_pending);
    feed_key('y');
    assert(handle_action(read_action()) == 1);
}

static void test_best_environment(void)
{
    reset_test();
    assert(best_load() == 0 && best_storage_ready && env_diagnostics == 1);
    assert(best_save() == 1 && env_set_calls == 0);
    score = 9020;
    quit();
    assert(strcmp(env_value, "9020") == 0 && env_set_calls == 1);
    assert(env_diagnostics == 1);
    best = score = 0;
    env_get_error = 0;
    assert(best_load() == 1 && best == 9020 && saved_best == 9020);
    assert(best_save() == 1 && env_set_calls == 1);
    best = 12345;
    env_set_error = -18;
    assert(best_save() == 0 && saved_best == 9020 && env_diagnostics == 1);
    env_set_error = 0;
    assert(best_save() == 1 && strcmp(env_value, "12345") == 0);
    best = 0;
    assert(best_load() == 1 && best == 12345);
    strcpy(env_value, "4294967295");
    assert(best_load() == 1 && best == 4294967295ul);
    strcpy(env_value, "4294967296");
    assert(best_load() == -1 && !best_storage_ready);
    best = 20;
    assert(best_save() == 0 && strcmp(env_value, "4294967296") == 0);
    strcpy(env_value, "123x");
    assert(best_load() == -1 && !best_storage_ready);
    strcpy(env_value, "12345678901");
    assert(best_load() == -1 && !best_storage_ready);
    env_get_error = -17;
    assert(best_load() == -1 && !best_storage_ready && env_diagnostics == 1);
}

static void test_buffer(void)
{
    unsigned length;

    reset_test();
    for (length = 0; length < CONSOLE_BUFFER_SIZE + 17; ++length) {
        put_byte((unsigned char)length);
        assert(console_used <= CONSOLE_BUFFER_SIZE);
    }
    assert(output_used == CONSOLE_BUFFER_SIZE);
    console_flush();
    assert(output_used == CONSOLE_BUFFER_SIZE + 17);
    assert(console_used == 0);
    for (length = 0; length < CONSOLE_BUFFER_SIZE + 17; ++length)
        assert(output[length] == (unsigned char)length);
}

static void test_undo_ring(void)
{
    unsigned long score;
    unsigned max_exp;
    int i;

    memset(board, 0, CELL_COUNT);
    undo_stack.count = 0;
    undo_stack.head = 0;
    for (i = 0; i < UNDO_DEPTH + 6; ++i) {
        board[0] = (uint8_t)(i + 1);
        undo_push(&undo_stack, board, (unsigned long)i, (unsigned)i);
    }
    assert(undo_stack.count == UNDO_DEPTH);
    assert(game_undo(board, &undo_stack, &score, &max_exp) == 1);
    assert(board[0] == UNDO_DEPTH + 6 && score == UNDO_DEPTH + 5u);
    assert(game_undo(board, &undo_stack, &score, &max_exp) == 1);
    assert(board[0] == UNDO_DEPTH + 5 && score == UNDO_DEPTH + 4u);
    board[0] = 99;
    undo_push(&undo_stack, board, 99, 12);
    assert(game_undo(board, &undo_stack, &score, &max_exp) == 1);
    assert(board[0] == 99 && score == 99 && max_exp == 12);
    for (i = UNDO_DEPTH + 3; i >= 6; --i) {
        assert(game_undo(board, &undo_stack, &score, &max_exp) == 1);
        assert(board[0] == i + 1 && score == (unsigned long)i);
        assert(max_exp == (unsigned)i);
    }
    assert(game_undo(board, &undo_stack, &score, &max_exp) == 0);
}

static void test_sound(void)
{
    reset_test();
    sound_available = snd_init();
    assert(sound_available == 1);
    play_merge();
    assert(last_snd_effect == SND_FX_TONE);
    play_win();
    assert(last_snd_effect == SND_FX_PRESET);
    play_game_over();
    assert(last_snd_effect == SND_FX_PRESET);
    assert(snd_fx_calls == 3);
}

int main(void)
{
    test_slide();
    test_spawn_and_can_move();
    test_apply_and_undo();
    test_undo_ring();
    test_max_tracking();
    test_ui();
    test_input();
    test_quit_confirmation();
    test_best_environment();
    test_buffer();
    test_sound();
    printf("2048 tests: 0 failures\n");
    return 0;
}
