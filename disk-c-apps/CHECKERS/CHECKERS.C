/*
 * CHECKERS - human (White) vs CPU (Black), dcc / CP/M 2.2.
 * American checkers: men move and jump one diagonal square forward, kings
 * move and jump in all four diagonal directions, jumps are compulsory and
 * multi-jump chains are played as one move. Signed pieces on a 0x88 board;
 * alpha-beta negamax is minimax with scores measured from the side to move.
 * All search storage is bounded.
 */
#include <stdlib.h>
#include <string.h>

#ifndef CHECKERS_TEST
#include "../../COMMON/DXSVC.H"
#endif

#define WHITE 1
#define BLACK (-1)
#define MAN 1
#define KING 2
#define MAX_CHAIN 12
#define MAX_MOVES 72
#define MAX_DEPTH 6
#define MAX_PLY 14
#define MATE_SCORE 28000
#define INFINITY_SCORE 30000
#define DRAW_CLOCK 80
#define NODE_LIMIT 40000UL
#define SEARCH_POLL_NODES 50
#define REPEAT_PLIES 4
#define POSITION_BYTES 18
#define HISTORY_SIZE 101

typedef struct {
    unsigned char from, to, count, promote;
    unsigned char cap[MAX_CHAIN];
} Move;

typedef struct {
    signed char piece;
    signed char captured[MAX_CHAIN];
    int clock;
    int eval;
} Undo;

/* The 0x88 board sits inside a border of OFFBOARD cells wide enough for the
 * longest jump. A border cell is never empty and never equals a piece, so move
 * scans stop on it without a separate bounds test. */
#define BOARD_BYTES 128
#define BOARD_BORDER 34
#define OFFBOARD 64
static signed char cells[BOARD_BORDER + BOARD_BYTES + BOARD_BORDER];
#define board (cells + BOARD_BORDER)
static int side, halfclock, eval_white;
static Move moves[MAX_PLY][MAX_MOVES];
static int move_count[MAX_PLY], order_score[MAX_PLY][MAX_MOVES];
static unsigned char order_idx[MAX_PLY][MAX_MOVES];
static int killers[MAX_PLY][2];
static unsigned char history[HISTORY_SIZE][POSITION_BYTES];
static int history_count;
static unsigned char search_history[MAX_PLY][POSITION_BYTES];
static unsigned long node_count;
static unsigned char nodes_until_poll;
static int search_stopped, engine_failed, completed_depth, search_score;
static const int piece_value[3] = {0, 100, 170};
static const signed char edge_distance[8] = {7, 5, 3, 1, 1, 3, 5, 7};
static int piece_eval_table[5][128];
static int eval_table_ready;

#ifdef CHECKERS_TEST
static int test_abort;
static int poll_search(void) { return test_abort; }
#else
static int poll_search(void);
#endif

/* Valid for any square index in -128..255, which covers every jump ray. */
static inline int on_board(int square)
{
    return (square & 0x88) == 0;
}

static void clear_board(void)
{
    int rank;

    memset(cells, OFFBOARD, sizeof(cells));
    for (rank = 0; rank < BOARD_BYTES; rank += 16) memset(&board[rank], 0, 8);
}

static inline int iabs(int value)
{
    return value < 0 ? -value : value;
}

/* Diagonal step list for one piece: men jump forward only, kings all four. */
static inline int step_list(int piece, int *steps)
{
    if (piece == KING) {
        steps[0] = 17;
        steps[1] = 15;
        steps[2] = -15;
        steps[3] = -17;
        return 4;
    }
    if (side == WHITE) {
        steps[0] = 17;
        steps[1] = 15;
    } else {
        steps[0] = -15;
        steps[1] = -17;
    }
    return 2;
}

/* Material plus placement for one piece; positive for White, negative for
 * Black. rank is the piece's own advance rank: 0 at home, 7 at crowning.
 * The table is built once on first use, so make/unmake and evaluation
 * become lookups instead of recomputing the placement score. */
static void build_piece_eval_table(void)
{
    int piece, square, p, rank, center, value;

    if (eval_table_ready) return;
    for (piece = -2; piece <= 2; ++piece) {
        p = piece < 0 ? -piece : piece;
        for (square = 0; square < 128; ++square) {
            rank = square >> 4;
            if (piece < 0) rank = 7 - rank;
            center = 14 - edge_distance[square & 7] - edge_distance[rank];
            value = piece_value[p];
            if (p == MAN) value += rank * 6 + center;
            else if (p == KING) value += center * 2;
            piece_eval_table[piece + 2][square] =
                piece < 0 ? -value : value;
        }
    }
    eval_table_ready = 1;
}

static inline int piece_eval(int piece, int square)
{
    if (!eval_table_ready) build_piece_eval_table();
    return piece_eval_table[piece + 2][square];
}

static void make_move(const Move *m, Undo *u)
{
    int from, to, i, piece, placed, value;

    /* Scalar indices avoid dcc's nested member/index load miscompilation. */
    from = m->from;
    to = m->to;
    piece = board[from];
    placed = piece;
    u->piece = (signed char)piece;
    u->clock = halfclock;
    u->eval = eval_white;
    eval_white += piece_eval(placed, to) - piece_eval(piece, from);
    board[from] = 0;
    for (i = 0; i < m->count; ++i) {
        value = board[m->cap[i]];
        u->captured[i] = (signed char)value;
        eval_white -= piece_eval(value, m->cap[i]);
        board[m->cap[i]] = 0;
    }
    if (iabs(placed) == MAN && (side == WHITE ? (to >> 4) == 7
                                         : (to >> 4) == 0)) {
        placed = side * KING;
        eval_white += piece_eval(placed, to) - piece_eval(piece, to);
    }
    board[to] = (signed char)placed;
    halfclock = m->count || placed != piece ? 0 : halfclock + 1;
    side = -side;
}

static void unmake_move(const Move *m, const Undo *u)
{
    int from, to, i;

    from = m->from;
    to = m->to;
    side = -side;
    board[to] = 0;
    board[from] = u->piece;
    for (i = 0; i < m->count; ++i)
        board[m->cap[i]] = u->captured[i];
    halfclock = u->clock;
    eval_white = u->eval;
}

static unsigned char chain_caps[MAX_CHAIN];
static int piece_squares[32];
static const unsigned char playable[32] = {
    0, 2, 4, 6,
    17, 19, 21, 23,
    32, 34, 36, 38,
    49, 51, 53, 55,
    64, 66, 68, 70,
    81, 83, 85, 87,
    96, 98, 100, 102,
    113, 115, 117, 119
};

/* Depth-first enumeration of complete jump chains for one piece. The piece
 * is lifted from its current square while the chain is explored and jumped
 * pieces are removed, then restored on the way out. A man that lands on the
 * crowning rank is crowned and the chain ends there; a chain stops at the
 * last square from which no further jump exists. */
static void add_chain_move(int ply, int from, int land, int count, int crowned)
{
    Move *dst;
    int i;

    if (move_count[ply] == MAX_MOVES) {
        engine_failed = 1;
        return;
    }
    dst = &moves[ply][move_count[ply]];
    dst->from = (unsigned char)from;
    dst->to = (unsigned char)land;
    dst->count = (unsigned char)count;
    dst->promote = (unsigned char)crowned;
    for (i = 0; i < count; ++i) dst->cap[i] = chain_caps[i];
    ++move_count[ply];
}

/* piece is the signed board value; only its magnitude is used for step and
 * crowning tests, so board writes always restore the true color. */
static int chain_walk(int ply, int from, int square, int piece, int depth,
                      int *steps, int p)
{
    int i, mid, land, value, crowned, found = 0;
    int n = p == KING ? 4 : 2;

    for (i = 0; i < n; ++i) {
        mid = square + steps[i];
        land = mid + steps[i];
        value = board[mid];
        /* For Black a border cell looks like an enemy, but the cell beyond
         * it is border too and so never empty. */
        if (value == 0 || (value > 0) == (side > 0)) continue;
        if (board[land] != 0) continue;
        found = 1;
        crowned = p == MAN
            && (side == WHITE ? (land >> 4) == 7 : (land >> 4) == 0);
        chain_caps[depth] = (unsigned char)mid;
        board[square] = 0;
        board[mid] = 0;
        board[land] = (signed char)piece;
        if (crowned || depth + 1 >= MAX_CHAIN
            || !chain_walk(ply, from, land, piece, depth + 1, steps, p)) {
            add_chain_move(ply, from, land, depth + 1, crowned);
        }
        board[land] = 0;
        board[mid] = (signed char)value;
        board[square] = (signed char)piece;
    }
    return found;
}

static void add_move(int ply, int from, int to)
{
    Move *dst;

    if (move_count[ply] == MAX_MOVES) {
        engine_failed = 1;
        return;
    }
    dst = &moves[ply][move_count[ply]];
    dst->from = (unsigned char)from;
    dst->to = (unsigned char)to;
    dst->count = 0;
    dst->promote = 0;
    ++move_count[ply];
}

/* True when the piece on *q has at least one jump. Most pieces have none, so
 * this avoids starting a chain_walk for them. */
static int can_jump(register const signed char *q, int king)
{
    if (side > 0) {
        if (q[17] < 0 && q[34] == 0) return 1;
        if (q[15] < 0 && q[30] == 0) return 1;
        if (!king) return 0;
        if (q[-15] < 0 && q[-30] == 0) return 1;
        return q[-17] < 0 && q[-34] == 0;
    }
    if (q[-17] > 0 && q[-34] == 0) return 1;
    if (q[-15] > 0 && q[-30] == 0) return 1;
    if (!king) return 0;
    if (q[15] > 0 && q[30] == 0) return 1;
    return q[17] > 0 && q[34] == 0;
}

/* Captures are compulsory: chains are generated first and quiet moves are
 * listed only when no piece can jump. */
static int generate_moves_mode(int ply, int leaf)
{
    int from, to, p, i, j, n, piece_count = 0, steps[4];
    register const unsigned char *pp;

    move_count[ply] = 0;
    /* Collect the side's pieces here so the quiet scan below reuses them
     * instead of rescanning the board. */
    for (pp = playable; pp != playable + 32; ++pp) {
        p = board[*pp];
        if (p == 0) continue;
        if (side < 0) p = -p;
        if (p < 0) continue;
        from = *pp;
        piece_squares[piece_count++] = from;
        if (can_jump(&board[from], p == KING)) {
            step_list(p, steps);
            chain_walk(ply, from, from, board[from], 0, steps, p);
        }
    }
    if (move_count[ply]) return move_count[ply];
    for (i = 0; i < piece_count; ++i) {
        from = piece_squares[i];
        p = board[from];
        if (side < 0) p = -p;
        n = step_list(p, steps);
        for (j = 0; j < n; ++j) {
            to = from + steps[j];
            if (board[to] == 0) {
                add_move(ply, from, to);
                if (leaf) return 1;
            }
        }
    }
    return move_count[ply];
}

static int generate_moves(int ply)
{
    return generate_moves_mode(ply, 0);
}

static void position_key(unsigned char *key)
{
    int r, f, p, idx = 0, low = 0, have_low = 0;

    /* Byte 17 is padding; zero it so keys compare equal everywhere. */
    memset(key, 0, POSITION_BYTES);
    for (r = 0; r < 8; ++r)
        for (f = r & 1; f < 8; f += 2) {
            p = board[r * 16 + f];
            p = p < 0 ? 8 - p : p;
            if (have_low) {
                key[idx++] = (unsigned char)(low | (p << 4));
                have_low = 0;
            } else {
                low = p;
                have_low = 1;
            }
        }
    key[16] = (unsigned char)(side == WHITE);
}

static void record_position(void)
{
    if (halfclock == 0) history_count = 0;
    if (history_count == HISTORY_SIZE) {
        engine_failed = 1;
        return;
    }
    position_key(history[history_count++]);
}

static int repetitions(const unsigned char *key)
{
    int i, count = 0;

    /* Callers only test for three or more, so stop at the third match. */
    for (i = 0; i < history_count; ++i) {
        if (memcmp(key, history[i], POSITION_BYTES) == 0 && ++count == 3)
            return 3;
    }
    return count;
}

/* Count the current node once, plus matching game and ancestor positions.
 * A capture or crown makes all positions before it unreachable, and no
 * position can recur in fewer than REPEAT_PLIES plies. */
static int search_repetition(int ply, const unsigned char *key)
{
    int i, count = 1;

    if (ply > 0 && halfclock >= ply) {
        count += repetitions(key);
        if (count >= 3) return 1;
    }
    for (i = ply - REPEAT_PLIES; i > 0 && ply - i <= halfclock; i -= 2)
        if (memcmp(key, search_history[i], POSITION_BYTES) == 0 && ++count == 3)
            return 1;
    return count >= 3;
}

/* Full-board White-relative score; the search keeps eval_white incrementally. */
static int evaluate_white(void)
{
    int s, score = 0;

    for (s = 0; s < 128; ++s) {
        if (s & 0x88) {
            s += 7;
            continue;
        }
        if (board[s]) score += piece_eval(board[s], s);
    }
    return score;
}

static void order_moves(int ply)
{
    int i, j, value, captured, pos;

    for (i = 0; i < move_count[ply]; ++i) {
        const Move *m = &moves[ply][i];
        if (m->count) {
            captured = 0;
            for (j = 0; j < m->count; ++j)
                captured += piece_value[iabs(board[m->cap[j]])];
            value = 10000 + captured * 10 + (m->promote ? 1000 : 0);
        } else {
            value = iabs(board[m->from]) == MAN
                ? (side == WHITE ? m->to >> 4 : 7 - (m->to >> 4)) * 8
                : (14 - edge_distance[m->to & 7]
                     - edge_distance[(m->to >> 4) & 7]) * 2;
        }
        j = m->from | (m->to << 8);
        if (!m->count) {
            if (j == killers[ply][0]) value += 5000;
            else if (j == killers[ply][1]) value += 4000;
        }
        /* Insert i into the permutation by score; the move array itself
         * is never reordered, so shifts move only indices. */
        pos = i;
        while (pos > 0 && order_score[ply][pos - 1] < value) {
            order_score[ply][pos] = order_score[ply][pos - 1];
            order_idx[ply][pos] = order_idx[ply][pos - 1];
            --pos;
        }
        order_idx[ply][pos] = (unsigned char)i;
        order_score[ply][pos] = value;
    }
}

static int search_tick(void)
{
    ++node_count;
    if (--nodes_until_poll == 0) {
        nodes_until_poll = SEARCH_POLL_NODES;
        if (poll_search()) search_stopped = 1;
    }
    if (node_count >= NODE_LIMIT || engine_failed) search_stopped = 1;
    return search_stopped;
}

/* Alpha-beta negamax. A capture move is searched at the same depth (capture
 * extension) so the horizon never stops mid-exchange; ply bounds recursion.
 * No legal moves means the side to move is blocked and loses. */
static int minimax(int depth, int ply, int alpha, int beta)
{
    int i, score, best = -INFINITY_SCORE;
    unsigned char key[POSITION_BYTES];
    Undo u;

    if (search_tick()) return 0;
    if (ply >= MAX_PLY) return side > 0 ? eval_white : -eval_white;
    if (generate_moves_mode(ply, depth <= 0) == 0) return -MATE_SCORE + ply;
    if (engine_failed) {
        search_stopped = 1;
        return 0;
    }
    if (halfclock >= DRAW_CLOCK) return 0;
    if (halfclock >= 4 && (history_count >= 2 || ply >= 5)) {
        position_key(key);
        if (search_repetition(ply, key)) return 0;
    }
    if (depth <= 0 && moves[ply][0].count == 0)
        return side > 0 ? eval_white : -eval_white;
    /* Quiet play uses one depth per ply, so shallower keys are never read. */
    if (depth >= REPEAT_PLIES && !moves[ply][0].count && ply > 0)
        position_key(search_history[ply]);
    order_moves(ply);
    for (i = 0; i < move_count[ply]; ++i) {
        int idx = order_idx[ply][i];
        make_move(&moves[ply][idx], &u);
        score = -minimax(depth - 1 + (moves[ply][idx].count ? 1 : 0),
                         ply + 1, -beta, -alpha);
        unmake_move(&moves[ply][idx], &u);
        if (search_stopped) return 0;
        if (score > best) best = score;
        if (score > alpha) alpha = score;
        if (alpha >= beta) {
            if (moves[ply][idx].count == 0) {
                killers[ply][1] = killers[ply][0];
                killers[ply][0] = moves[ply][idx].from | (moves[ply][idx].to << 8);
            }
            break;
        }
    }
    return best;
}

static int choose_move(Move *choice, int max_depth)
{
    int depth, i, score, best, best_index;
    Move candidate;
    Undo u;

    node_count = 0;
    nodes_until_poll = SEARCH_POLL_NODES;
    search_stopped = 0;
    completed_depth = 0;
    search_score = 0;
    memset(killers, 0, sizeof(killers));
    if (max_depth < 1 || max_depth > MAX_DEPTH) {
        engine_failed = 1;
        return 0;
    }
    if (generate_moves(0) == 0) return 0;
    eval_white = evaluate_white();
    order_moves(0);
    for (depth = 1; depth <= max_depth; ++depth) {
        best = -INFINITY_SCORE;
        best_index = 0;
        memcpy(&candidate, &moves[0][order_idx[0][0]], sizeof(Move));
        for (i = 0; i < move_count[0]; ++i) {
            int idx = order_idx[0][i];
            make_move(&moves[0][idx], &u);
            score = -minimax(depth - 1, 1, -INFINITY_SCORE, -best);
            unmake_move(&moves[0][idx], &u);
            if (search_stopped || engine_failed) break;
            if (score > best) {
                best = score;
                best_index = i;
                memcpy(&candidate, &moves[0][idx], sizeof(Move));
            }
        }
        if (search_stopped || engine_failed) break;
        memcpy(choice, &candidate, sizeof(Move));
        search_score = best;
        completed_depth = depth;
        /* Search the previous iteration's best move first. */
        if (best_index != 0) {
            int j, best_move = order_idx[0][best_index];
            for (j = best_index; j > 0; --j)
                order_idx[0][j] = order_idx[0][j - 1];
            order_idx[0][0] = (unsigned char)best_move;
        }
        if (best >= MATE_SCORE - MAX_PLY) break;
    }
    return completed_depth > 0 && !engine_failed;
}

/* Search depth for the three UI levels: 1 = 4 plies, 2 = 5, 3 = 6. */
static inline int level_depth(int level)
{
    return level + 3;
}

static void new_position(void)
{
    int r, f;

    clear_board();
    for (r = 0; r < 8; ++r)
        for (f = 0; f < 8; ++f)
            if (((r + f) & 1) == 0) {
                if (r < 3) board[r * 16 + f] = MAN;
                else if (r > 4) board[r * 16 + f] = -MAN;
            }
    side = WHITE;
    halfclock = 0;
    history_count = 0;
    engine_failed = 0;
    eval_white = evaluate_white();
    record_position();
}

static int start_piece(int square)
{
    int rank = square >> 4;

    if ((rank + (square & 7)) & 1) return 0;
    return rank < 3 ? MAN : rank > 4 ? -MAN : 0;
}

/* Black's answer to White's first move, taken from a table so it is played at
   once at every level. Returns 0 for any other position. */
static int opening_reply(Move *choice)
{
    int s, p, was, i, from = -1, to = -1, reply_from, reply_to;

    if (side != BLACK) return 0;
    for (s = 0; s < 128; ++s) {
        if (s & 0x88) {
            s += 7;
            continue;
        }
        p = board[s];
        was = start_piece(s);
        if (p == was) continue;
        if (p == 0 && was == MAN && from < 0) from = s;
        else if (was == 0 && p == MAN && to < 0) to = s;
        else return 0;
    }
    if (from < 0 || to < 0) return 0;

    reply_from = 81; /* b6-c5 */
    reply_to = 66;
    /* e3-d4 or g3-h4: f6-g5 */
    if ((from == 36 && to == 51) || to == 55) {
        reply_from = 85;
        reply_to = 70;
    }
    generate_moves(0);
    for (i = 0; i < move_count[0]; ++i)
        if (moves[0][i].from == reply_from && moves[0][i].to == reply_to) {
            memcpy(choice, &moves[0][i], sizeof(Move));
            completed_depth = node_count = 0;
            return 1;
        }
    return 0;
}

#ifndef CHECKERS_TEST
#define CONSOLE_BUFFER_SIZE 2048
/* Layout for the 80-column, 30-row terminal. */
#define BOARD_TOP 5
#define BOARD_LEFT 5
#define CELL_WIDTH 6
#define CELL_HEIGHT 3
#define CHIP_PAD ((CELL_WIDTH - 3) / 2)
#define FRAME_SIDE 2
#define FRAME_BOTTOM (BOARD_TOP + 8 * CELL_HEIGHT)
#define BOARD_RIGHT (BOARD_LEFT + 8 * CELL_WIDTH)
#define PANEL_COL (BOARD_RIGHT + FRAME_SIDE + 2)
#define STATUS_ROW (FRAME_BOTTOM + 1)
#define KEY_UP 256
#define KEY_DOWN 257
#define KEY_LEFT 258
#define KEY_RIGHT 259
#define KEY_ESCAPE 260
#define KEY_QUIT 261
#define NODE_DISPLAY_STEP 250
#define THINK_TONE_HZ 1000
#define THINK_COMPLETE_MS 50

static unsigned char console_buffer[CONSOLE_BUFFER_SIZE];
static unsigned console_used;
static int cursor_square, selected_square, hint_from, hint_to;
static int selection_step, selection_square;
static unsigned char legal_targets[128];
static unsigned char drawn_background[64], drawn_glyph[64];
static int level = 1, quit_requested, game_over;
static int escape_state, wins, losses, draws;
static int sound_available;
static char last_move[8], tip_move[8];
static const char *message;

static void console_flush(void)
{
    unsigned i;

    for (i = 0; i < console_used; ++i)
        bios(4, console_buffer[i]);
    console_used = 0;
}

static inline void write_byte(unsigned char byte)
{
    if (console_used == CONSOLE_BUFFER_SIZE) console_flush();
    console_buffer[console_used++] = byte;
}

static inline void search_pip(void)
{
    if (sound_available) snd_tone(1, THINK_TONE_HZ, THINK_COMPLETE_MS);
}

static void write_text(const char *text)
{
    unsigned char byte;

    while (*text) {
        byte = (unsigned char)*text++;
        write_byte(byte);
    }
}

static void write_spaces(int count)
{
    while (count-- > 0) write_byte(' ');
}

static void write_number(int n)
{
    char digits[6];
    unsigned magnitude, count = 0;
    unsigned char byte;

    if (n < 0) write_byte('-');
    magnitude = n < 0 ? 0u - (unsigned)n : (unsigned)n;
    do {
        digits[count++] = '0' + magnitude % 10;
        magnitude /= 10;
    } while (magnitude);
    while (count) {
        byte = digits[--count];
        write_byte(byte);
    }
}

static void write_long(unsigned long n)
{
    char digits[10];
    unsigned count = 0;
    unsigned char byte;

    do {
        digits[count++] = '0' + (unsigned)(n % 10);
        n /= 10;
    } while (n);
    while (count) {
        byte = digits[--count];
        write_byte(byte);
    }
}

static void cursor(int row, int col)
{
    write_text("\033[");
    write_number(row);
    write_byte(';');
    write_number(col);
    write_byte('H');
}

static inline void color(int code)
{
    write_text("\033[");
    write_number(code);
    write_byte('m');
}

static void panel_line(int row, const char *text)
{
    cursor(row, PANEL_COL);
    write_text("\033[0m\033[K");
    write_text(text);
}

static void write_nodes(void)
{
    panel_line(20, "Nodes: ");
    write_long(node_count);
}

static void move_text(const Move *m, char *text)
{
    text[0] = 'a' + m->from % 16;
    text[1] = '1' + m->from / 16;
    text[2] = m->count ? 'x' : '-';
    text[3] = 'a' + m->to % 16;
    text[4] = '1' + m->to / 16;
    text[5] = m->promote ? 'K' : ' ';
    text[6] = 0;
}

static void draw_cell(int square)
{
    static const char letters[] = " MK";
    int rank, file, index, row, col, p;
    unsigned char background, glyph;

    rank = square / 16;
    file = square & 7;
    index = rank * 8 + file;
    /* Playable dark squares are green; the light squares stay grey so the
       checkers lattice is visible at a glance. */
    background = ((rank + file) & 1) ? 100 : 42;
    if (square == hint_from || square == hint_to || legal_targets[square]) background = 106;
    if (square == selected_square) background = 103;
    if (square == cursor_square) background = 105;
    p = board[square];
    if (p > 0) glyph = letters[p];
    else if (p < 0) glyph = letters[-p] + 32;
    else if (square == hint_to) glyph = '*';
    else glyph = legal_targets[square] ? '.' : ' ';

    /* The glyph determines the chip, and the cursor has its own background. */
    if (drawn_background[index] == background && drawn_glyph[index] == glyph) return;
    drawn_background[index] = background;
    drawn_glyph[index] = glyph;

    row = BOARD_TOP + (7 - rank) * CELL_HEIGHT;
    col = BOARD_LEFT + file * CELL_WIDTH;
    cursor(row, col);
    color(background);
    write_spaces(CELL_WIDTH);
    cursor(row + CELL_HEIGHT - 1, col);
    write_spaces(CELL_WIDTH);
    cursor(row + CELL_HEIGHT / 2, col);
    write_spaces(CHIP_PAD);
    /* Each piece sits on its own white or black chip, so it is readable on
       any square colour. */
    if (p > 0) {
        color(107);
        color(30);
    } else if (p < 0) {
        color(40);
        color(97);
    } else {
        color((background == 42 || background == 100) ? 97 : 30);
    }
    write_byte(square == cursor_square ? '[' : ' ');
    write_byte(glyph);
    write_byte(square == cursor_square ? ']' : ' ');
    color(background);
    write_spaces(CELL_WIDTH - CHIP_PAD - 3);
    write_text("\033[0m");
}

static void draw_board(void)
{
    int r, f;

    for (r = 0; r < 8; ++r)
        for (f = 0; f < 8; ++f)
            draw_cell(r * 16 + f);
}

static void draw_panel(void)
{
    int square, white_count = 0, black_count = 0;

    for (square = 0; square < 128; ++square) {
        if (square & 0x88) {
            square += 7;
            continue;
        }
        if (board[square] > 0) ++white_count;
        else if (board[square] < 0) ++black_count;
    }
    panel_line(6, "\033[36mHUMAN vs CPU");
    panel_line(8, "\033[97mWHITE: \033[107;30m M K ");
    panel_line(9, "\033[97mBLACK: \033[40;97m m k ");
    panel_line(11, "LEVEL: ");
    write_number(level);
    if (level == 1) write_text("  Fast");
    else if (level == 2) write_text("  Standard");
    else write_text("  Hard");
    panel_line(12, "Minimax / alpha-beta");
    panel_line(13, "TAKEN YOU/CPU: ");
    write_number(12 - black_count);
    write_text(" / ");
    write_number(12 - white_count);
    panel_line(14, side == WHITE ? "\033[36mYour turn (White)"
                                 : "\033[33mCPU thinking...");
    if (game_over) panel_line(14, "GAME OVER - N to replay");
    panel_line(16, "LAST: ");
    write_text(last_move);
    panel_line(17, "TIP:  ");
    write_text(tip_move);
    panel_line(19, "Search depth: ");
    write_number(completed_depth);
    write_nodes();
    panel_line(22, "Wins: ");
    write_number(wins);
    panel_line(23, "Losses: ");
    write_number(losses);
    panel_line(24, "Draws: ");
    write_number(draws);
    cursor(STATUS_ROW, 3);
    write_text("\033[0m\033[K\033[33m");
    write_text(message);
    write_text("\033[0m");
    console_flush();
}

static void draw_frame(void)
{
    int r, c;

    memset(drawn_background, 0, sizeof(drawn_background));
    write_text("\033[2J\033[H\033[?25l");
    cursor(1, 3);
    write_text("\033[36mCHECKERS\033[0m \033[33mZ80\033[0m  -  VT100");
    cursor(2, 3);
    write_text("Arrows Move  SPACE/ENTER Select & Move  T Tip  Q/Ctrl-C Quit");
    cursor(3, 3);
    write_text("1/2/3 Level  N New Game  ESC Cancel selection / Save & Quit");
    color(44);
    cursor(BOARD_TOP - 1, BOARD_LEFT - FRAME_SIDE);
    write_spaces(8 * CELL_WIDTH + 2 * FRAME_SIDE);
    for (r = BOARD_TOP; r < FRAME_BOTTOM; ++r) {
        cursor(r, BOARD_LEFT - FRAME_SIDE);
        write_spaces(FRAME_SIDE);
        cursor(r, BOARD_RIGHT);
        write_spaces(FRAME_SIDE);
    }
    cursor(FRAME_BOTTOM, BOARD_LEFT - FRAME_SIDE);
    write_spaces(8 * CELL_WIDTH + 2 * FRAME_SIDE);
    color(97);
    for (c = 0; c < 8; ++c) {
        cursor(FRAME_BOTTOM, BOARD_LEFT + c * CELL_WIDTH + CHIP_PAD + 1);
        write_byte('a' + c);
    }
    write_text("\033[0m");
    for (r = 0; r < 8; ++r) {
        cursor(BOARD_TOP + r * CELL_HEIGHT + CELL_HEIGHT / 2, BOARD_LEFT - FRAME_SIDE - 1);
        write_number(8 - r);
    }
    draw_board();
    draw_panel();
}

static int read_action(void)
{
    int ch;

    ch = bdos(6, 255) & 255;
    if (!ch) {
        if (escape_state && !svc_timer_active(0)) {
            escape_state = 0;
            return KEY_ESCAPE;
        }
        return 0;
    }
    if (ch == 3 || ch == 'q' || ch == 'Q') {
        escape_state = 0;
        return KEY_QUIT;
    }
    if (escape_state == 2) {
        escape_state = 0;
        if (ch == 'A') return KEY_UP;
        if (ch == 'B') return KEY_DOWN;
        if (ch == 'C') return KEY_RIGHT;
        if (ch == 'D') return KEY_LEFT;
        return 0;
    }
    if (escape_state == 1) {
        escape_state = 0;
        if (ch == '[' || ch == 'O') {
            escape_state = 2;
            return 0;
        }
        return KEY_ESCAPE;
    }
    if (ch == 27) {
        escape_state = 1;
        svc_start_timer(0, 120);
        return 0;
    }
    if (ch == 5) return KEY_UP;
    if (ch == 24) return KEY_DOWN;
    if (ch == 19) return KEY_LEFT;
    if (ch == 4) return KEY_RIGHT;
    if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
    return ch;
}

static int poll_abort(void)
{
    int action;

    action = read_action();
    if (action == KEY_QUIT || action == KEY_ESCAPE) quit_requested = 1;
    return quit_requested;
}

static int poll_search(void)
{
    if (poll_abort()) return 1;
    /* A search never exceeds NODE_LIMIT nodes, so 16 bits are enough. */
    if ((unsigned)node_count % NODE_DISPLAY_STEP == 0) {
        write_nodes();
        console_flush();
    }
    return 0;
}

static void clear_selection(void)
{
    selected_square = hint_from = hint_to = -1;
    selection_step = 0;
    memset(legal_targets, 0, sizeof(legal_targets));
}

static void finish_turn(void)
{
    unsigned char key[POSITION_BYTES];
    int count;

    count = generate_moves(0);
    position_key(key);
    if (engine_failed) {
        message = "ERROR: checkers engine storage exhausted. Q to quit.";
        game_over = 1;
    } else if (count == 0) {
        game_over = 1;
        if (side == WHITE) {
            ++losses;
            message = "NO MOVES LEFT - CPU wins! N for a new game.";
        } else {
            ++wins;
            message = "CPU HAS NO MOVES - You win! N for a new game.";
        }
    } else if (halfclock >= DRAW_CLOCK) {
        game_over = 1;
        ++draws;
        message = "DRAW - No capture or crown in 40 moves. N for a new game.";
    } else if (repetitions(key) >= 3) {
        game_over = 1;
        ++draws;
        message = "DRAW - Threefold repetition. N for a new game.";
    } else {
        message = side == WHITE
            ? "Select a White piece, then a dotted destination."
            : "CPU thinking... Q or ESC quits during search.";
    }
}

static void play_move(const Move *m)
{
    Undo u;

    move_text(m, last_move);
    make_move(m, &u);
    record_position();
    clear_selection();
    tip_move[0] = 0;
    finish_turn();
    draw_board();
    draw_panel();
}

static int at_start(void)
{
    int s;

    if (side != WHITE || history_count != 1 || halfclock != 0) return 0;
    for (s = 0; s < 128; ++s) {
        if (s & 0x88) {
            s += 7;
            continue;
        }
        if (board[s] != start_piece(s)) return 0;
    }
    return 1;
}

/* All seven openings are sound, so the tip for the start position is a random
   one of them, without a search. Returns 0 for any other position. */
static int opening_tip(Move *choice)
{
    int count, pick;

    if (!at_start()) return 0;
    count = generate_moves(0);
    if (!count) return 0;
    pick = (int)(svc_random_u16() % (unsigned)count);
    memcpy(choice, &moves[0][pick], sizeof(Move));
    completed_depth = node_count = 0;
    return 1;
}

static void show_tip(void)
{
    Move m;
    int found;

    clear_selection();
    message = "Thinking about a tip... Q or ESC quits during search.";
    draw_panel();
    found = opening_tip(&m) || choose_move(&m, level_depth(level));
    if (!found) {
        if (!quit_requested) {
            search_pip();
            message = engine_failed ? "ERROR: tip search failed."
                                    : "No legal tip.";
        } else {
            message = "Tip cancelled.";
        }
        draw_board();
        draw_panel();
        return;
    }
    if (quit_requested) {
        message = "Tip cancelled.";
        draw_board();
        draw_panel();
        return;
    }
    search_pip();
    clear_selection();
    hint_from = m.from;
    hint_to = m.count ? 2 * (int)m.cap[0] - m.from : m.to;
    cursor_square = m.from;
    move_text(&m, tip_move);
    message = "TIP: select the source, then the * landing.";
    generate_moves(0);
    draw_board();
    draw_panel();
}

static int next_landing(const Move *m)
{
    if (!m->count) return m->to;
    return 2 * (int)m->cap[selection_step] - selection_square;
}

static void selection_targets(void)
{
    int i;
    memset(legal_targets, 0, sizeof(legal_targets));
    for (i = 0; i < move_count[0]; ++i)
        legal_targets[next_landing(&moves[0][i])] = 1;
}

static void human_select(void)
{
    int i, count;

    if (selected_square >= 0 && legal_targets[cursor_square]) {
        count = 0;
        for (i = 0; i < move_count[0]; ++i)
            if (next_landing(&moves[0][i]) == cursor_square) {
                if (count != i)
                    memcpy(&moves[0][count], &moves[0][i], sizeof(Move));
                ++count;
            }
        move_count[0] = count;
        ++selection_step;
        selection_square = cursor_square;
        if (!moves[0][0].count || selection_step == moves[0][0].count) {
            play_move(&moves[0][0]);
            return;
        }
        selection_targets();
        message = "Select the next highlighted jump landing.";
        draw_board();
        draw_panel();
        return;
    }
    if (selected_square < 0 || board[cursor_square] > 0) {
        if (board[cursor_square] <= 0) {
            message = "Select one of your White pieces first.";
        } else if (selected_square == cursor_square) {
            clear_selection();
            message = "Selection cancelled.";
        } else {
            clear_selection();
            selected_square = cursor_square;
            selection_square = cursor_square;
            generate_moves(0);
            count = 0;
            for (i = 0; i < move_count[0]; ++i)
                if (moves[0][i].from == selected_square) {
                    if (count != i)
                        memcpy(&moves[0][count], &moves[0][i], sizeof(Move));
                    ++count;
                }
            move_count[0] = count;
            selection_targets();
            message = "Select a highlighted landing; choose each jump in turn.";
        }
        draw_board();
        draw_panel();
        return;
    }
    message = "Illegal move. Choose a dotted destination.";
    draw_panel();
}

static void start_game(void)
{
    new_position();
    game_over = 0;
    cursor_square = 34;
    clear_selection();
    last_move[0] = tip_move[0] = 0;
    completed_depth = node_count = 0;
    finish_turn();
    draw_frame();
}

/* CHECKERS.SAV: a fixed header (magic, board, rules state, level, score,
   last move) in explicit little-endian bytes, followed by history_count
   position keys so repetition draws still work after a restore. It is
   written with raw BDOS sequential record calls; stdio would add ~6 KB of
   runtime. */
#define SAVE_FILE "CHECKERS.SAV"
#define SAVE_MAGIC "CHKSAV1"
#define SAVE_BOARD 8
#define SAVE_STATE (SAVE_BOARD + 128)
#define SAVE_HEADER (SAVE_STATE + 19)
#define F_OPEN 15
#define F_CLOSE 16
#define F_DELETE 19
#define F_READ 20
#define F_WRITE 21
#define F_MAKE 22
#define F_DMA 26

#ifndef CHECKERS_FILE_BDOS
static int file_bdos(int fn, void *arg)
{
    return bdos(fn, (int)arg) & 255;
}
#define CHECKERS_FILE_BDOS file_bdos
#endif

static unsigned char save_header[SAVE_HEADER];
#define SAVED(n) save_header[SAVE_STATE + (n)]
static unsigned char save_fcb[36], save_record[128];
static unsigned save_used;
static int save_failed;

static void put16(unsigned char *p, int value)
{
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)((unsigned)value >> 8);
}

static unsigned get16(const unsigned char *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

/* Current drive, CHECKERS.SAV, extent and record counters cleared. The FCB
   name field is "CHECKERS" and the extension field is "SAV". */
static void save_reset(void)
{
    memset(save_fcb, 0, sizeof(save_fcb));
    memcpy(save_fcb + 1, "CHECKERSSAV", 11);
    save_failed = 0;
}

static void discard_save(void)
{
    save_reset();
    CHECKERS_FILE_BDOS(F_DELETE, save_fcb);
}

static void save_write(const unsigned char *data, unsigned length)
{
    unsigned chunk;

    while (length && !save_failed) {
        chunk = 128 - save_used;
        if (chunk > length) chunk = length;
        memcpy(save_record + save_used, data, chunk);
        save_used += chunk;
        data += chunk;
        length -= chunk;
        if (save_used == 128) {
            if (CHECKERS_FILE_BDOS(F_WRITE, save_fcb) != 0) save_failed = 1;
            save_used = 0;
        }
    }
}

static int save_read(unsigned char *data, unsigned length)
{
    unsigned chunk;

    while (length) {
        if (save_used == 128) {
            if (CHECKERS_FILE_BDOS(F_READ, save_fcb) != 0) return 0;
            save_used = 0;
        }
        chunk = 128 - save_used;
        if (chunk > length) chunk = length;
        memcpy(data, save_record + save_used, chunk);
        save_used += chunk;
        data += chunk;
        length -= chunk;
    }
    return 1;
}

static int save_game(void)
{
    int i, failed;

    memcpy(save_header, SAVE_MAGIC, SAVE_BOARD);
    for (i = 0; i < BOARD_BYTES; ++i)
        save_header[SAVE_BOARD + i] = (unsigned char)(on_board(i) ? board[i] : 0);
    SAVED(0) = (unsigned char)(side == WHITE);
    SAVED(1) = (unsigned char)level;
    SAVED(2) = (unsigned char)game_over;
    SAVED(3) = (unsigned char)history_count;
    put16(&SAVED(4), halfclock);
    put16(&SAVED(6), wins);
    put16(&SAVED(8), losses);
    put16(&SAVED(10), draws);
    memcpy(&SAVED(12), last_move, 7);
    discard_save();
    save_reset();
    if (CHECKERS_FILE_BDOS(F_MAKE, save_fcb) == 255) return 0;
    CHECKERS_FILE_BDOS(F_DMA, save_record);
    save_used = 0;
    save_write(save_header, SAVE_HEADER);
    save_write(history[0], (unsigned)history_count * POSITION_BYTES);
    if (save_used && !save_failed) {
        memset(save_record + save_used, 26, 128 - save_used);
        if (CHECKERS_FILE_BDOS(F_WRITE, save_fcb) != 0) save_failed = 1;
    }
    if (CHECKERS_FILE_BDOS(F_CLOSE, save_fcb) == 255) save_failed = 1;
    failed = save_failed;
    if (failed) discard_save();
    return !failed;
}

static int load_game(void)
{
    unsigned char key[POSITION_BYTES];
    int i, p, count, white_count = 0, black_count = 0;

    save_reset();
    if (CHECKERS_FILE_BDOS(F_OPEN, save_fcb) == 255) return 0;
    CHECKERS_FILE_BDOS(F_DMA, save_record);
    save_used = 128;
    count = 0;
    if (save_read(save_header, SAVE_HEADER)
        && memcmp(save_header, SAVE_MAGIC, SAVE_BOARD) == 0) {
        count = SAVED(3);
        if (count > HISTORY_SIZE
            || !save_read(history[0], (unsigned)count * POSITION_BYTES))
            count = 0;
    }
    CHECKERS_FILE_BDOS(F_CLOSE, save_fcb);
    /* The 16-bit clock and score fields must stay non-negative ints. */
    for (i = 5; i <= 11; i += 2)
        if (SAVED(i) & 0x80) count = 0;
    if (!count || SAVED(0) > 1 || SAVED(1) < 1 || SAVED(1) > 3
        || SAVED(2) > 1 || get16(&SAVED(4)) > DRAW_CLOCK
        || (unsigned)count != get16(&SAVED(4)) + 1) return 0;
    for (i = 0; i < 128; ++i) {
        p = (signed char)save_header[SAVE_BOARD + i];
        if (p < -KING || p > KING
            || (p && ((i & 0x88) || (((i >> 4) + (i & 7)) & 1)))) return 0;
        if (p > 0) ++white_count;
        if (p < 0) ++black_count;
        if ((p == MAN && i >> 4 == 7) || (p == -MAN && i >> 4 == 0)) return 0;
    }
    if (white_count > 12 || black_count > 12) return 0;
    clear_board();
    for (i = 0; i < BOARD_BYTES; ++i)
        if (on_board(i)) board[i] = (signed char)save_header[SAVE_BOARD + i];
    side = SAVED(0) ? WHITE : BLACK;
    halfclock = (int)get16(&SAVED(4));
    history_count = count;
    engine_failed = 0;
    position_key(key);
    if (memcmp(key, history[count - 1], POSITION_BYTES) != 0) return 0;
    level = SAVED(1);
    game_over = SAVED(2);
    wins = (int)get16(&SAVED(6));
    losses = (int)get16(&SAVED(8));
    draws = (int)get16(&SAVED(10));
    memcpy(last_move, &SAVED(12), 7);
    last_move[6] = 0;
    eval_white = evaluate_white();
    tip_move[0] = 0;
    cursor_square = 34;
    clear_selection();
    completed_depth = node_count = 0;
    if (game_over) message = "Saved game restored: GAME OVER - N for a new game.";
    else {
        finish_turn();
        if (side == WHITE && !game_over)
            message = "Saved game restored. Your move (White).";
    }
    return 1;
}

/* Returns 2 after saving, 1 to exit without saving, or 0 to resume play with
   quit_requested cleared. */
static int confirm_quit(void)
{
    const char *resume_message = message;
    int action;

    message = "QUIT: Y Save & quit   N Quit without saving   ESC Resume";
    draw_panel();
    for (;;) {
        action = read_action();
        if (action == 'Y') {
            if (save_game()) return 2;
            message = "ERROR: could not write " SAVE_FILE ". N quits, ESC resumes.";
            draw_panel();
        } else if (action == 'N' || action == KEY_QUIT) {
            /* An older save would otherwise reload a game the player dropped. */
            discard_save();
            return 1;
        } else if (action == KEY_ESCAPE) {
            quit_requested = 0;
            message = resume_message;
            draw_panel();
            return 0;
        }
    }
}

static void handle_action(int action)
{
    int old, next, step;

    if (action == KEY_QUIT) {
        quit_requested = 1;
        return;
    }
    if (action == KEY_ESCAPE) {
        if (selected_square < 0) {
            quit_requested = 1;
        } else {
            clear_selection();
            message = "Selection cancelled.";
            draw_board();
            draw_panel();
        }
        return;
    }
    if (action == 'N') {
        start_game();
        return;
    }
    if (action >= '1' && action <= '3') {
        level = action - '0';
        draw_panel();
        return;
    }
    if (game_over) return;
    if (action == 'T') {
        show_tip();
        return;
    }
    if (action == ' ' || action == 13 || action == 10) {
        human_select();
        return;
    }
    /* An if chain, not a nested ternary: dcc's peephole mis-schedules the
       cursor_square load for the ternary form once on_board is inlined. */
    if (action == KEY_UP) step = 16;
    else if (action == KEY_DOWN) step = -16;
    else if (action == KEY_LEFT) step = -1;
    else if (action == KEY_RIGHT) step = 1;
    else return;
    old = cursor_square;
    next = old + step;
    if (on_board(next)) {
        cursor_square = next;
        draw_cell(old);
        draw_cell(next);
        console_flush();
    }
}

int main(void)
{
    int action, saved = 0;
    Move m;

    sound_available = snd_init();
    if (load_game()) draw_frame();
    else start_game();
    for (;;) {
        if (quit_requested) {
            saved = confirm_quit();
            if (saved) break;
            continue;
        }
        if (side == BLACK && !game_over) {
            if (poll_abort()) continue;
            draw_panel();
            if ((opening_reply(&m) || choose_move(&m, level_depth(level)))
                && !quit_requested) {
                search_pip();
                play_move(&m);
            } else if (!quit_requested) {
                search_pip();
                game_over = 1;
                message = "ERROR: CPU search failed. N to restart or Q to quit.";
                draw_panel();
            }
        } else {
            action = read_action();
            if (action) handle_action(action);
        }
    }
    cursor(STATUS_ROW, 1);
    write_text("\033[K\033[0m\033[?25hThanks for playing CHECKERS!\r\n");
    if (saved == 2) write_text("Game saved to " SAVE_FILE "; run CHECKERS again to continue.\r\n");
    console_flush();
    return 0;
}
#endif
