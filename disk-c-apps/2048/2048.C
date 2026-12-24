#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "../../COMMON/DXSVC.H"

#define BOARD_SIZE 4
#define CELL_COUNT 16
#define UNDO_DEPTH 64
#define CONSOLE_BUFFER_SIZE 2048
#define ESCAPE_KEY 27

enum direction {
    DIR_NONE,
    DIR_UP,
    DIR_DOWN,
    DIR_LEFT,
    DIR_RIGHT
};

typedef struct {
    uint8_t boards[UNDO_DEPTH][CELL_COUNT];
    unsigned long scores[UNDO_DEPTH];
    unsigned max_exps[UNDO_DEPTH];
    int head;
    int count;
} UndoStack;

static unsigned long tile_value(uint8_t exponent)
{
    return 1ul << exponent;
}

/* Slide one row or column in the given direction, merging equal neighbours
 * once. Returns 1 when the line changed. */
static int slide_line(uint8_t *board, int direction, int line,
                     unsigned long *score_delta, unsigned *max_exp)
{
    uint8_t input[BOARD_SIZE];
    uint8_t output[BOARD_SIZE];
    int i, write_index, last_merged, changed;

    for (i = 0; i < BOARD_SIZE; ++i) {
        if (direction == DIR_LEFT)
            input[i] = board[line * BOARD_SIZE + i];
        else if (direction == DIR_RIGHT)
            input[i] = board[line * BOARD_SIZE + (BOARD_SIZE - 1 - i)];
        else if (direction == DIR_UP)
            input[i] = board[i * BOARD_SIZE + line];
        else
            input[i] = board[(BOARD_SIZE - 1 - i) * BOARD_SIZE + line];
    }

    for (i = 0; i < BOARD_SIZE; ++i) output[i] = 0;
    write_index = 0;
    last_merged = 0;
    changed = 0;
    for (i = 0; i < BOARD_SIZE; ++i) {
        uint8_t value = input[i];
        if (!value) continue;
        if (write_index && !last_merged && output[write_index - 1] == value) {
            output[write_index - 1]++;
            if (output[write_index - 1] > *max_exp)
                *max_exp = output[write_index - 1];
            *score_delta += tile_value(output[write_index - 1]);
            last_merged = 1;
            changed = 1;
        } else {
            output[write_index++] = value;
            last_merged = 0;
        }
    }

    for (i = 0; i < BOARD_SIZE; ++i) {
        uint8_t value = output[i];
        if (value == input[i]) continue;
        changed = 1;
        if (direction == DIR_LEFT)
            board[line * BOARD_SIZE + i] = value;
        else if (direction == DIR_RIGHT)
            board[line * BOARD_SIZE + (BOARD_SIZE - 1 - i)] = value;
        else if (direction == DIR_UP)
            board[i * BOARD_SIZE + line] = value;
        else
            board[(BOARD_SIZE - 1 - i) * BOARD_SIZE + line] = value;
    }
    return changed;
}

static int game_slide(uint8_t *board, int direction, unsigned long *score_delta,
                      unsigned *max_exp)
{
    int line, changed;

    *score_delta = 0;
    changed = 0;
    for (line = 0; line < BOARD_SIZE; ++line)
        if (slide_line(board, direction, line, score_delta, max_exp))
            changed = 1;
    return changed;
}

static int game_can_move(const uint8_t *board)
{
    int index;

    for (index = 0; index < CELL_COUNT; ++index)
        if (!board[index]) return 1;
    for (index = 0; index < CELL_COUNT; ++index) {
        int row = index / BOARD_SIZE, column = index % BOARD_SIZE;
        if (column + 1 < BOARD_SIZE && board[index] == board[index + 1])
            return 1;
        if (row + 1 < BOARD_SIZE && board[index] == board[index + BOARD_SIZE])
            return 1;
    }
    return 0;
}

static int game_spawn(uint8_t *board, unsigned (*random_u16)(void))
{
    uint8_t empties[CELL_COUNT];
    int count, index, pick;

    count = 0;
    for (index = 0; index < CELL_COUNT; ++index)
        if (!board[index]) empties[count++] = (uint8_t)index;
    if (!count) return 0;
    pick = (int)(random_u16() % (unsigned)count);
    board[empties[pick]] = (random_u16() % 10u == 0u) ? 2 : 1;
    return empties[pick] + 1;
}

static void game_new_board(uint8_t *board, unsigned (*random_u16)(void))
{
    memset(board, 0, CELL_COUNT);
    game_spawn(board, random_u16);
    game_spawn(board, random_u16);
}

static void undo_push(UndoStack *stack, const uint8_t *board,
                      unsigned long score, unsigned max_exp)
{
    int index = stack->head;

    memcpy(stack->boards[index], board, CELL_COUNT);
    stack->scores[index] = score;
    stack->max_exps[index] = max_exp;
    stack->head = (index + 1) % UNDO_DEPTH;
    if (stack->count < UNDO_DEPTH) ++stack->count;
}

static int game_undo(uint8_t *board, UndoStack *stack,
                     unsigned long *score, unsigned *max_exp)
{
    int index;

    if (!stack->count) return 0;
    index = stack->head - 1;
    if (index < 0) index += UNDO_DEPTH;
    stack->head = index;
    --stack->count;
    memcpy(board, stack->boards[index], CELL_COUNT);
    *score = stack->scores[index];
    *max_exp = stack->max_exps[index];
    return 1;
}

/* Apply a move. Returns 1 when the board changed, in which case the
 * pre-move state is pushed for undo and a new tile is spawned. */
static int game_apply_move(uint8_t *board, int direction,
                           unsigned (*random_u16)(void), UndoStack *stack,
                           unsigned long *score, unsigned *max_exp)
{
    uint8_t before[CELL_COUNT];
    unsigned long score_before, score_delta;
    unsigned max_before;
    int index;

    memcpy(before, board, CELL_COUNT);
    score_before = *score;
    max_before = *max_exp;
    if (!game_slide(board, direction, &score_delta, max_exp))
        return 0;
    undo_push(stack, before, score_before, max_before);
    *score += score_delta;
    index = game_spawn(board, random_u16);
    if (index > 0 && board[index - 1] > *max_exp)
        *max_exp = board[index - 1];
    return 1;
}

/* ------------------------------------------------------------------ */
/* Console and game state                                              */
/* ------------------------------------------------------------------ */

static uint8_t console_buffer[CONSOLE_BUFFER_SIZE];
static unsigned console_used;

static uint8_t board[CELL_COUNT];
static uint8_t rendered[CELL_COUNT];
static unsigned long score, best, saved_best;
static unsigned long rendered_score, rendered_best;
static int best_storage_ready;
static unsigned max_exp;
static unsigned moves;
static unsigned rendered_moves;
static int game_over, won_announced, escape_state, quit_pending;
static UndoStack undo_stack;
static const char *message, *message_before_quit;
static const char *rendered_message;
static int sound_available;

static const uint8_t tile_colors[] = {
    236, 230, 223, 215, 209, 203, 197, 179, 178, 172, 166, 160
};

static void console_flush(void)
{
    unsigned index;

    for (index = 0; index < console_used; ++index)
        bios(4, console_buffer[index]);
    console_used = 0;
}

static inline void put_byte(unsigned char byte)
{
    if (console_used == CONSOLE_BUFFER_SIZE)
        console_flush();
    console_buffer[console_used++] = byte;
}

static void write_text(const char *text)
{
    while (*text != '\0')
        put_byte((unsigned char)*text++);
}

static void write_unsigned_long(unsigned long value)
{
    char digits[12];
    int count;

    if (!value) {
        put_byte('0');
        return;
    }
    count = 0;
    while (value) {
        digits[count++] = '0' + (int)(value % 10u);
        value /= 10u;
    }
    while (count)
        put_byte((unsigned char)digits[--count]);
}

static void move_cursor(int row, int column)
{
    put_byte(ESCAPE_KEY);
    put_byte('[');
    write_unsigned_long((unsigned long)row);
    put_byte(';');
    write_unsigned_long((unsigned long)column);
    put_byte('H');
}

static void write_color(uint8_t color, uint8_t foreground)
{
    put_byte(ESCAPE_KEY);
    put_byte('[');
    put_byte('4');
    put_byte('8');
    put_byte(';');
    put_byte('5');
    put_byte(';');
    write_unsigned_long((unsigned long)color);
    put_byte(';');
    put_byte('3');
    put_byte('8');
    put_byte(';');
    put_byte('5');
    put_byte(';');
    write_unsigned_long((unsigned long)foreground);
    put_byte('m');
}

static void reset_color(void)
{
    write_text("\033[0m");
}

static void clear_screen(void)
{
    write_text("\033[0m\033[2J\033[H");
}

static void hide_cursor(void)
{
    write_text("\033[?25l");
}

/* Five-row tiles fill the board area on the 80 by 30 terminal. */
static void draw_cell(int row, int column)
{
    int index, digits, pad, left, line;
    uint8_t exponent, color;

    index = row * BOARD_SIZE + column;
    exponent = board[index];
    color = exponent < sizeof(tile_colors) ? tile_colors[exponent] : 88;
    digits = exponent < 4 ? 1 : exponent < 7 ? 2 : exponent < 10 ? 3 :
              exponent < 14 ? 4 : exponent < 17 ? 5 :
              exponent < 20 ? 6 : exponent < 24 ? 7 :
              exponent < 27 ? 8 : exponent < 30 ? 9 : 10;
    left = (10 - digits) / 2;
    write_color(color, exponent == 0 || exponent >= 6 ? 255 : 234);
    for (line = 0; line < 5; ++line) {
        move_cursor(4 + row * 6 + line, 3 + column * 11);
        if (line != 2 || !exponent) {
            for (pad = 0; pad < 10; ++pad) put_byte(' ');
        } else {
            for (pad = 0; pad < left; ++pad) put_byte(' ');
            write_unsigned_long(tile_value(exponent));
            for (pad = 0; pad < 10 - left - digits; ++pad) put_byte(' ');
        }
    }
    reset_color();
}

static void draw_board_diff(void)
{
    int row, column;

    for (row = 0; row < BOARD_SIZE; ++row) {
        for (column = 0; column < BOARD_SIZE; ++column) {
            if (rendered[row * BOARD_SIZE + column] == board[row * BOARD_SIZE + column])
                continue;
            draw_cell(row, column);
            rendered[row * BOARD_SIZE + column] = board[row * BOARD_SIZE + column];
        }
    }
}

static void draw_panel(void)
{
    if (!rendered_message || score != rendered_score) {
        move_cursor(4, 51);
        write_text("\033[KScore: ");
        write_unsigned_long(score);
        rendered_score = score;
    }
    if (!rendered_message || best != rendered_best) {
        move_cursor(7, 51);
        write_text("\033[KBest:  ");
        write_unsigned_long(best);
        rendered_best = best;
    }
    if (!rendered_message || moves != rendered_moves) {
        move_cursor(10, 51);
        write_text("\033[KMoves: ");
        write_unsigned_long((unsigned long)moves);
        rendered_moves = moves;
    }
    /* Status messages point to immutable text. */
    if (message != rendered_message) {
        move_cursor(28, 3);
        write_text("\033[K");
        write_text(message);
        rendered_message = message;
    }
}

static void draw_full(void)
{
    int row, column;

    clear_screen();
    hide_cursor();
    move_cursor(1, 3);
    write_text("2048");
    move_cursor(2, 3);
    write_text("Join equal tiles. Reach 2048 and keep going!");
    move_cursor(14, 51);
    write_text("HOW TO PLAY");
    move_cursor(16, 51);
    write_text("Arrows / WASD / HJKL  Move");
    move_cursor(19, 51);
    write_text("U  Undo     R  Restart");
    move_cursor(22, 51);
    write_text("?  Help     Q  Quit");
    for (row = 0; row < BOARD_SIZE; ++row)
        for (column = 0; column < BOARD_SIZE; ++column) {
            draw_cell(row, column);
            rendered[row * BOARD_SIZE + column] = board[row * BOARD_SIZE + column];
        }
    rendered_message = NULL;
    draw_panel();
    console_flush();
}

static void start_game(void)
{
    int index;

    game_new_board(board, svc_random_u16);
    score = 0;
    max_exp = 0;
    for (index = 0; index < CELL_COUNT; ++index)
        if (board[index] > max_exp) max_exp = board[index];
    moves = 0;
    game_over = 0;
    won_announced = 0;
    quit_pending = 0;
    undo_stack.head = 0;
    undo_stack.count = 0;
    message = "Your move.";
}

static void play_merge(void)
{
    if (sound_available) snd_tone(1, 880, 50);
}

static void play_win(void)
{
    if (sound_available) snd_preset(1, SND_FANFARE);
}

static void play_game_over(void)
{
    if (sound_available) snd_preset(1, SND_GAME_OVER);
}

static void play_cancel(void)
{
    if (sound_available) snd_preset(1, SND_MENU_CANCEL);
}

static void play_confirm(void)
{
    if (sound_available) snd_preset(1, SND_MENU_CONFIRM);
}

/* Scores use decimal text in the persistent supervisor environment. */
#define BEST_ENV_KEY "GAME_2048_BEST"
#define ENV_NOT_FOUND (-20)

static int best_load(void)
{
    char value[11];
    unsigned long parsed;
    int length, previous, i;

    best_storage_ready = 0;
    saved_best = 0;
    previous = svc_error_output(0);
    length = svc_env_get(BEST_ENV_KEY, value, sizeof(value));
    svc_error_output(previous);
    if (length == ENV_NOT_FOUND) {
        best_storage_ready = 1;
        return 0;
    }
    if (length <= 0 || length > 10) return -1;
    parsed = 0;
    for (i = 0; i < length; ++i) {
        unsigned digit;
        if (value[i] < '0' || value[i] > '9') return -1;
        digit = (unsigned)(value[i] - '0');
        if (parsed > 429496729ul ||
            (parsed == 429496729ul && digit > 5)) return -1;
        parsed = parsed * 10ul + digit;
    }
    best = saved_best = parsed;
    best_storage_ready = 1;
    return 1;
}

static int best_save(void)
{
    char value[11];
    unsigned long remaining;
    int index, previous, result;

    if (!best_storage_ready) return 0;
    if (best <= saved_best) return 1;
    index = 10;
    value[index] = 0;
    remaining = best;
    do {
        value[--index] = '0' + (int)(remaining % 10ul);
        remaining /= 10ul;
    } while (remaining);
    previous = svc_error_output(0);
    result = svc_env_set(BEST_ENV_KEY, value + index);
    svc_error_output(previous);
    if (result < 0) return 0;
    saved_best = best;
    return 1;
}

static int read_action(void)
{
    int ch;

    ch = bdos(6, 255) & 255;
    if (!ch) {
        if (escape_state && !svc_timer_active(0)) {
            escape_state = 0;
            return 27;
        }
        return 0;
    }
    if (escape_state == 2) {
        escape_state = 0;
        if (ch == 'A') return DIR_UP;
        if (ch == 'B') return DIR_DOWN;
        if (ch == 'C') return DIR_RIGHT;
        if (ch == 'D') return DIR_LEFT;
        return 0;
    }
    if (escape_state == 1) {
        escape_state = 0;
        if (ch == '[' || ch == 'O') {
            escape_state = 2;
            return 0;
        }
        return 27;
    }
    if (ch == 27) {
        escape_state = 1;
        svc_start_timer(0, 120);
        return 0;
    }
    if (ch == 5) return DIR_UP;
    if (ch == 24) return DIR_DOWN;
    if (ch == 19) return DIR_LEFT;
    if (ch == 4) return DIR_RIGHT;
    if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
    return ch;
}

static void handle_move(int direction)
{
    unsigned long score_before;

    if (game_over) return;
    score_before = score;
    if (game_apply_move(board, direction, svc_random_u16, &undo_stack,
                        &score, &max_exp)) {
        ++moves;
        if (score > best) best = score;
        if (max_exp >= 11 && !won_announced) {
            won_announced = 1;
            message = "2048! Keep going.";
            play_win();
        } else {
            message = "Your move.";
            if (score > score_before) play_merge();
        }
        if (!game_can_move(board)) {
            game_over = 1;
            message = "GAME OVER - R restart, Q quit.";
            play_game_over();
            if (!best_save())
                message = "GAME OVER - Best score not saved. R restart, Q quit.";
        }
        draw_board_diff();
        draw_panel();
        console_flush();
    } else {
        message = "No move that way.";
        draw_panel();
        console_flush();
    }
}

static void handle_undo(void)
{
    if (game_undo(board, &undo_stack, &score, &max_exp)) {
        game_over = 0;
        if (moves) --moves;
        message = "Undone.";
        play_cancel();
        draw_board_diff();
        draw_panel();
        console_flush();
    } else {
        message = "Nothing to undo.";
        draw_panel();
        console_flush();
    }
}

static void handle_restart(void)
{
    start_game();
    play_confirm();
    draw_full();
}

static void quit(void)
{
    if (score > best) best = score;
    move_cursor(29, 3);
    if (!best_save())
        write_text("\033[0m\033[?25hBest score not saved.\r\n");
    else
        write_text("\033[0m\033[?25hThanks for playing 2048!\r\n");
    console_flush();
}

/* Return 1 only after an explicit confirmation. */
static int handle_action(int action)
{
    if (quit_pending) {
        if (action == 'Y') return 1;
        if (action == 'N' || action == 27) {
            quit_pending = 0;
            message = message_before_quit;
            draw_panel();
            console_flush();
        }
        return 0;
    }
    if (action == DIR_UP) handle_move(DIR_UP);
    else if (action == DIR_DOWN) handle_move(DIR_DOWN);
    else if (action == DIR_LEFT) handle_move(DIR_LEFT);
    else if (action == DIR_RIGHT) handle_move(DIR_RIGHT);
    else if (action == 'W') handle_move(DIR_UP);
    else if (action == 'A') handle_move(DIR_LEFT);
    else if (action == 'S') handle_move(DIR_DOWN);
    else if (action == 'D') handle_move(DIR_RIGHT);
    else if (action == 'H') handle_move(DIR_LEFT);
    else if (action == 'J') handle_move(DIR_DOWN);
    else if (action == 'K') handle_move(DIR_UP);
    else if (action == 'L') handle_move(DIR_RIGHT);
    else if (action == 'U') handle_undo();
    else if (action == 'R') handle_restart();
    else if (action == '?') {
        message = "Arrows/HJKL/WASD move. U undo, R restart, Q quit.";
        draw_panel();
        console_flush();
    } else if (action == 'Q' || action == 27) {
        quit_pending = 1;
        message_before_quit = message;
        message = "Quit game? Y yes, N or Esc cancel.";
        draw_panel();
        console_flush();
    }
    return 0;
}

int main(void)
{
    int action;

    action = best_load();
    sound_available = snd_init();
    start_game();
    if (action < 0) message = "Best score unavailable; it will not be saved.";
    draw_full();
    for (;;) {
        action = read_action();
        if (action && handle_action(action)) {
            quit();
            break;
        }
    }
    return 0;
}
