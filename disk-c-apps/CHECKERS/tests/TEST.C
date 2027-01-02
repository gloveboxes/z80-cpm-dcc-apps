#define CHECKERS_TEST
#include "../CHECKERS.C"
#include <stdio.h>

static int failures;

static void check(int condition, const char *name)
{
    if (!condition) {
        printf("FAIL: %s\n", name);
        ++failures;
    }
}

static int sq(int rank, int file)
{
    return rank * 16 + file;
}

/* Fixture: eight rows top-down (rank 7 first), '.' empty, 'W'/'K' White
 * man/king, 'm'/'k' Black man/king, then " w" or " b" and an optional
 * halfmove clock. Pieces must sit on playable squares. */
static void load_board(const char *text)
{
    int rank = 7, file = 0, p;
    char ch;

    clear_board();
    while (*text && *text != ' ') {
        ch = *text++;
        if (ch == '/') {
            --rank;
            file = 0;
        } else {
            p = ch == 'W' ? MAN : ch == 'K' ? KING
              : ch == 'm' ? -MAN : ch == 'k' ? -KING : 0;
            if (ch == '.') {
                ++file;
                continue;
            }
            if (p == 0 || ((rank + file) & 1)) {
                check(0, "valid fixture board");
                return;
            }
            board[rank * 16 + file] = (signed char)p;
            ++file;
        }
    }
    ++text;
    side = *text == 'w' ? WHITE : BLACK;
    ++text;
    while (*text == ' ') ++text;
    halfclock = 0;
    while (*text >= '0' && *text <= '9') halfclock = halfclock * 10 + *text++ - '0';
    eval_white = evaluate_white();
    history_count = 0;
    engine_failed = 0;
    record_position();
}

static int find_move(int from, int to, int count, Move *m)
{
    int i;

    generate_moves(0);
    for (i = 0; i < move_count[0]; ++i)
        if (moves[0][i].from == from && moves[0][i].to == to
            && (count < 0 || moves[0][i].count == count)) {
            *m = moves[0][i];
            return 1;
        }
    return 0;
}

static int play(int from, int to)
{
    Move m;
    Undo u;

    if (!find_move(from, to, -1, &m)) {
        check(0, "play a legal move");
        return 0;
    }
    make_move(&m, &u);
    record_position();
    return 1;
}

/* Pure perft: capture extension is a search concept, not part of move
 * counting, so every move decrements the depth by one. */
static unsigned long perft(int depth, int ply)
{
    unsigned long count = 0;
    int i;
    Undo u;

    if (!depth) return 1;
    generate_moves(ply);
    if (depth == 1) return (unsigned long)move_count[ply];
    for (i = 0; i < move_count[ply]; ++i) {
        make_move(&moves[ply][i], &u);
        count += perft(depth - 1, ply + 1);
        unmake_move(&moves[ply][i], &u);
    }
    return count;
}

static void perft_case(const char *name, const char *fixture, int depth,
                       unsigned long expected)
{
    unsigned char before[POSITION_BYTES], after[POSITION_BYTES];
    unsigned long count;
    int old_clock, old_eval;

    if (fixture) load_board(fixture);
    else new_position();
    position_key(before);
    old_clock = halfclock;
    old_eval = eval_white;
    count = perft(depth, 0);
    position_key(after);
    if (count != expected) {
        printf("Perft %s depth %d expected %lu, got %lu\n",
               name, depth, expected, count);
        check(0, name);
    }
    check(memcmp(before, after, POSITION_BYTES) == 0 && halfclock == old_clock
          && eval_white == old_eval, "perft restores position");
    check(!engine_failed, "move capacity");
}

/* Depths 1-3 also run under dcc/ntvcm; deeper ones only natively. */
#define START_POS ".m.m.m.m" "/" "m.m.m.m." "/" ".m.m.m.m" "/" "........" "/" \
    "........" "/" "W.W.W.W." "/" ".W.W.W.W" "/" "W.W.W.W. w"
/* Black to move: one forced double chain, (5,3)x(4,4)->(3,5)x(2,6)->(1,7);
 * the (6,0) man's quiet move must be excluded. */
#define CHAIN_POS "........" "/" "m......." "/" "...m...." "/" "....W..." "/" \
    "........" "/" "......W." "/" ".W......" "/" "........ b"
/* Black to move: the (2,2) king jumps backwards over (3,3) then (5,5). */
#define KING_POS ".m......" "/" "........" "/" ".....W.." "/" "........" "/" \
    "...W...." "/" "..k....." "/" "........" "/" "W....... b"
/* Regression: after W c3-d4, B b6-c5, W d4-e3 the only Black move is the
 * (5,3)x(4,2)->(3,1) capture. Chain generation previously restored vacated
 * squares with the wrong piece sign, inventing jumps over own men. */
#define SIGNBUG_POS ".m.m.m.m" "/" "m.m.m.m." "/" "...m.m.m" "/" "m.W....." "/" \
    "........" "/" "..W.W.W." "/" ".W.W.W.W" "/" "W.W.W.W. b"
/* White to move: the (5,3) man jumps (4,6) and crowns on (7,5); the chain
 * must end there even though (7,5) could jump (6,6)->(5,7). */
#define CROWNCHAIN_POS "........" "/" "....m.m." "/" "...W...." "/" "........" "/" \
    "........" "/" "........" "/" "........" "/" "........ w"
/* White to move with clock 5: the (6,0) man crowns quietly on (7,1). */
#define CROWNMOVE_POS "........" "/" "W......." "/" "........" "/" "........" "/" \
    "........" "/" "........" "/" ".m......" "/" "........ w 5"
/* Black to move: the (3,3) king must jump backwards over (4,2)->(5,1). */
#define BKINGJUMP_POS "........" "/" "........" "/" "........" "/" "..W....." "/" \
    "...k...." "/" "........" "/" "........" "/" "W....... b"
/* White to move: the (4,4) king jumps forward over (5,3)->(6,2). */
#define WKINGJUMP_POS "........" "/" "........" "/" "...m...." "/" "....K..." "/" \
    "........" "/" "........" "/" "........" "/" "k....... w"
/* White to move: the (2,2) man may not jump backwards over the (1,1) man. */
#define NOBACKJMP_POS "........" "/" "........" "/" "........" "/" "........" "/" \
    "........" "/" "..W....." "/" ".m......" "/" "........ w"
/* Black to move, completely blockaded by White men on (5,1) and (4,2). */
#define BLOCKED_POS "........" "/" "m......." "/" ".W......" "/" "..W....." "/" \
    "........" "/" "........" "/" "........" "/" "........ b"
/* White to move: only (4,0)->(5,1) blocks the (6,0) man; (4,2)->(5,1)
 * lets Black capture back onto the vacated (4,2). */
#define MATE1_POS "........" "/" "m......." "/" "........" "/" "W.W....." "/" \
    "........" "/" "........" "/" "........" "/" "........ w"
/* Kings shuttle: men can never revisit squares, so only kings cycle.
 * White (2,2)<->(3,3), Black (7,5)<->(6,4); neither king is ever adjacent
 * to an enemy, so every move in the cycle is a quiet move. */
#define REP_POS ".....k.." "/" "........" "/" "........" "/" "........" "/" \
    "........" "/" "..K....." "/" "........" "/" "........ w"

static void perft_tests(void)
{
    perft_case("initial", NULL, 1, 7UL);
    perft_case("initial", NULL, 2, 49UL);
    perft_case("initial", NULL, 3, 302UL);
    perft_case("chain", CHAIN_POS, 1, 1UL);
    perft_case("chain", CHAIN_POS, 2, 2UL);
    perft_case("chain", CHAIN_POS, 3, 4UL);
    perft_case("king chain", KING_POS, 1, 1UL);
    perft_case("king chain", KING_POS, 2, 1UL);
    perft_case("king chain", KING_POS, 3, 6UL);
    perft_case("signbug", SIGNBUG_POS, 1, 1UL);
    perft_case("signbug", SIGNBUG_POS, 2, 6UL);
    perft_case("signbug", SIGNBUG_POS, 3, 48UL);
#ifndef _DCC_
    perft_case("initial", NULL, 4, 1469UL);
    perft_case("initial", NULL, 5, 7361UL);
    perft_case("initial", NULL, 6, 36768UL);
    perft_case("initial", NULL, 7, 179740UL);
    perft_case("chain", CHAIN_POS, 4, 6UL);
    perft_case("king chain", KING_POS, 4, 12UL);
    perft_case("signbug", SIGNBUG_POS, 4, 249UL);
#endif
    puts("CHECKERS perft PASS");
}

static void rule_tests(void)
{
    Move m;
    Undo u;
    unsigned char key[POSITION_BYTES], key2[POSITION_BYTES];
    int i;

    /* Compulsory capture; a multi-jump chain is one atomic move. */
    load_board(CHAIN_POS);
    check(generate_moves(0) == 1, "compulsory capture excludes quiet moves");
    check(moves[0][0].from == sq(5, 3) && moves[0][0].to == sq(1, 7)
          && moves[0][0].count == 2 && !moves[0][0].promote,
          "double chain is one move");
    check(moves[0][0].cap[0] == sq(4, 4) && moves[0][0].cap[1] == sq(2, 6),
          "chain records the jumped pieces");
    check(!find_move(sq(6, 0), sq(5, 1), -1, &m),
          "quiet move excluded while a capture exists");
    make_move(&moves[0][0], &u);
    check(board[sq(5, 3)] == 0 && board[sq(4, 4)] == 0
          && board[sq(2, 6)] == 0 && board[sq(1, 7)] == -MAN
          && halfclock == 0, "chain capture state");
    unmake_move(&moves[0][0], &u);
    check(board[sq(5, 3)] == -MAN && board[sq(4, 4)] == MAN
          && board[sq(2, 6)] == MAN && board[sq(1, 7)] == 0,
          "chain capture restoration");

    /* Men move and jump forward only. */
    load_board(NOBACKJMP_POS);
    check(generate_moves(0) == 2, "men have only forward quiet moves");
    for (i = 0; i < move_count[0]; ++i) {
        check(moves[0][i].count == 0 && moves[0][i].to != sq(0, 0),
              "a man never jumps backwards");
    }

    /* Kings move and jump in all four diagonal directions. */
    load_board(BKINGJUMP_POS);
    check(generate_moves(0) == 1 && moves[0][0].from == sq(3, 3)
          && moves[0][0].to == sq(5, 1) && moves[0][0].count == 1,
          "Black king jumps backwards");
    load_board(WKINGJUMP_POS);
    check(generate_moves(0) == 1 && moves[0][0].from == sq(4, 4)
          && moves[0][0].to == sq(6, 2) && moves[0][0].count == 1,
          "White king jumps forward");

    /* A quiet move onto the crowning rank promotes and resets the clock. */
    load_board(CROWNMOVE_POS);
    check(find_move(sq(6, 0), sq(7, 1), -1, &m) && !m.promote,
          "man crowning move is quiet");
    make_move(&m, &u);
    check(board[sq(7, 1)] == KING && halfclock == 0, "crowning state");
    unmake_move(&m, &u);
    check(board[sq(6, 0)] == MAN && board[sq(7, 1)] == 0 && halfclock == 5,
          "crowning restoration");

    load_board("........" "/" "........" "/" "........" "/" "........" "/"
               "........" "/" "........" "/" ".m......" "/" "........ b 5");
    check(find_move(sq(1, 1), sq(0, 0), 0, &m), "Black crowning move");
    make_move(&m, &u);
    check(board[0] == -KING && halfclock == 0 && eval_white == evaluate_white(),
          "Black crowns and resets the clock and evaluation");
    unmake_move(&m, &u);
    check(board[sq(1, 1)] == -MAN && halfclock == 5
          && eval_white == evaluate_white(), "Black crown restores state");

    load_board("........" "/" "........" "/" "........" "/" "........" "/"
               "........" "/" "m......." "/" ".W.W...." "/" "........ b");
    check(generate_moves(0) == 1 && moves[0][0].count == 1
          && moves[0][0].to == sq(0, 2) && moves[0][0].promote,
          "Black crowning capture ends the chain");
    memcpy(&m, &moves[0][0], sizeof(Move));
    make_move(&m, &u);
    check(board[sq(0, 2)] == -KING && board[sq(1, 3)] == MAN
          && eval_white == evaluate_white(), "Black capture crowns correctly");
    unmake_move(&m, &u);
    check(board[sq(2, 0)] == -MAN && board[sq(1, 1)] == MAN
          && eval_white == evaluate_white(), "Black capture crown restores state");

    load_board("........" "/" "........" "/" ".....m.." "/" "........" "/"
               "...m...." "/" "........" "/" ".m......" "/" "W....... w");
    check(generate_moves(0) == 1 && moves[0][0].count == 3
          && moves[0][0].to == sq(6, 6), "three jumps cannot stop early");

    load_board("........" "/" "........" "/" ".m.m...." "/" "........" "/"
               ".m.m...." "/" "..K....." "/" "........" "/" "........ w");
    position_key(key);
    check(generate_moves(0) == 2 && moves[0][0].to == sq(2, 2)
          && moves[0][1].to == sq(2, 2), "two king loops return to origin");
    memcpy(&m, &moves[0][0], sizeof(Move));
    make_move(&m, &u);
    unmake_move(&m, &u);
    position_key(key2);
    check(memcmp(key, key2, POSITION_BYTES) == 0 && eval_white == evaluate_white(),
          "king loop restores board and evaluation");

    /* Crowning ends a man's chain even when further jumps exist. */
    load_board(CROWNCHAIN_POS);
    check(generate_moves(0) == 1 && moves[0][0].from == sq(5, 3)
          && moves[0][0].to == sq(7, 5) && moves[0][0].count == 1
          && moves[0][0].promote, "crowning ends the chain");

    /* A side with no moves is blocked and loses. */
    load_board(BLOCKED_POS);
    check(generate_moves(0) == 0, "blockaded side has no moves");
    check(!choose_move(&m, 2), "no search result in a blocked position");
    load_board(MATE1_POS);
    check(choose_move(&m, 1) && search_score == MATE_SCORE - 1,
          "mate in one by blockade");
    make_move(&m, &u);
    check(generate_moves(0) == 0, "blockade delivered");
    unmake_move(&m, &u);

    /* The halfmove clock counts quiet moves. All four moves stay in the
     * corners and never create a capture opportunity. */
    new_position();
    check(play(sq(2, 0), sq(3, 1)) && halfclock == 1, "quiet move sets clock");
    check(play(sq(5, 7), sq(4, 6)) && halfclock == 2, "Black quiet move");
    check(play(sq(2, 2), sq(3, 3)) && halfclock == 3, "White quiet move");
    check(play(sq(5, 5), sq(4, 4)) && halfclock == 4, "Black quiet move");

    /* Threefold repetition is detected inside the recorded history. */
    load_board(REP_POS);
    for (i = 0; i < 2; ++i) {
        play(sq(2, 2), sq(3, 3));
        play(sq(7, 5), sq(6, 4));
        play(sq(3, 3), sq(2, 2));
        play(sq(6, 4), sq(7, 5));
    }
    position_key(key);
    check(repetitions(key) == 3, "exact threefold repetition");
    side = -side;
    position_key(key2);
    check(memcmp(key, key2, POSITION_BYTES) != 0,
          "position key includes the side to move");

    /* Replay the king cycle in the search path without recording game moves. */
    load_board(REP_POS);
    for (i = 1; i <= 8; ++i) {
        int from, to;
        if (i % 4 == 1) { from = sq(2, 2); to = sq(3, 3); }
        else if (i % 4 == 2) { from = sq(7, 5); to = sq(6, 4); }
        else if (i % 4 == 3) { from = sq(3, 3); to = sq(2, 2); }
        else { from = sq(6, 4); to = sq(7, 5); }
        check(find_move(from, to, 0, &m), "search cycle move");
        make_move(&m, &u);
        position_key(search_history[i]);
        if (i == 4 || i == 8)
            check(search_repetition(i, search_history[i]) == (i == 8),
                  "search draw requires three actual occurrences");
    }
    check(history_count == 1, "search repetition leaves game history intact");
    halfclock = 0;
    check(!search_repetition(8, search_history[8]),
          "irreversible move excludes earlier positions");

    /* The draw clock stops the search. */
    load_board(START_POS);
    halfclock = DRAW_CLOCK;
    check(minimax(2, 0, -INFINITY_SCORE, INFINITY_SCORE) == 0,
          "draw clock returns a draw score");

    /* Levels 1-3 search 4, 5 and 6 plies. */
    check(level_depth(1) == 4 && level_depth(2) == 5 && level_depth(3) == 6,
          "level depths");
    puts("CHECKERS special rules PASS");
}

/* Reference scoring recomputed per square; independent of piece_eval. */
static int reference_white_score(void)
{
    int s, p, player, rank, file, center, value, score = 0;

    for (s = 0; s < 128; ++s) {
        if (s & 0x88) {
            s += 7;
            continue;
        }
        p = board[s];
        if (!p) continue;
        player = p > 0 ? WHITE : BLACK;
        p = p < 0 ? -p : p;
        rank = player == WHITE ? s >> 4 : 7 - (s >> 4);
        file = s & 7;
        center = 14 - (file * 2 - 7 < 0 ? 7 - file * 2 : file * 2 - 7)
                      - (rank * 2 - 7 < 0 ? 7 - rank * 2 : rank * 2 - 7);
        value = p == MAN ? 100 : 170;
        if (p == MAN) value += rank * 6 + center;
        else value += center * 2;
        score += player * value;
    }
    return score;
}

static int eval_mismatches;

static void eval_walk(int depth, int ply)
{
    int i;
    Undo u;

    if (eval_white != reference_white_score()) ++eval_mismatches;
    if (!depth) return;
    generate_moves(ply);
    for (i = 0; i < move_count[ply]; ++i) {
        make_move(&moves[ply][i], &u);
        eval_walk(depth - 1, ply + 1);
        unmake_move(&moves[ply][i], &u);
    }
}

static void eval_tests(void)
{
    static const char *fixtures[] = {
        START_POS, CHAIN_POS, KING_POS, SIGNBUG_POS, CROWNCHAIN_POS
    };
    unsigned i;

    for (i = 0; i < sizeof(fixtures) / sizeof(fixtures[0]); ++i) {
        load_board(fixtures[i]);
        eval_white = evaluate_white();
        check(eval_white == reference_white_score(),
              "full evaluation matches reference");
        eval_mismatches = 0;
        eval_walk(3, 0);
        check(eval_mismatches == 0,
              "incremental evaluation tracks make/unmake");
    }
    puts("CHECKERS incremental evaluation PASS");
}

static void search_restoration(int depth)
{
    static signed char before[128];
    static unsigned char old_history[HISTORY_SIZE][POSITION_BYTES];
    int old_side, old_clock, old_count, old_eval;
    Move m;

    memcpy(before, board, BOARD_BYTES);
    memcpy(old_history, history, sizeof(history));
    old_side = side;
    old_clock = halfclock;
    old_count = history_count;
    old_eval = eval_white;
    check(choose_move(&m, depth), "search returns a move");
    check(completed_depth > 0 && completed_depth <= depth
          && node_count <= NODE_LIMIT, "bounded, completed minimax iteration");
    check(memcmp(before, board, BOARD_BYTES) == 0
          && memcmp(old_history, history, sizeof(history)) == 0
          && side == old_side && halfclock == old_clock
          && history_count == old_count && eval_white == old_eval,
          "CPU search restores all state");
    check(eval_white == reference_white_score(),
          "search restores the incremental evaluation");
    generate_moves(0);
    for (old_count = 0; old_count < move_count[0]; ++old_count)
        if (moves[0][old_count].from == m.from
            && moves[0][old_count].to == m.to
            && moves[0][old_count].count == m.count
            && moves[0][old_count].promote == m.promote) break;
    check(old_count < move_count[0], "CPU chooses a legal move");
}

/* Independent unpruned minimax with the same terminal and leaf rules as the
 * engine. The draw-clock and repetition checks never fire for the fixtures
 * (clock 0, history holds only the loaded position), so they are omitted.
 * Capture extension applies below the root; choose_move searches root moves
 * at depth-1 without extension, mirrored by oracle_root. */
static int oracle(int depth, int ply)
{
    int i, value, best = -INFINITY_SCORE;
    Undo u;

    if (ply >= MAX_PLY) return side > 0 ? eval_white : -eval_white;
    if (!generate_moves(ply)) return -MATE_SCORE + ply;
    if (depth <= 0 && moves[ply][0].count == 0)
        return side > 0 ? eval_white : -eval_white;
    for (i = 0; i < move_count[ply]; ++i) {
        make_move(&moves[ply][i], &u);
        value = -oracle(depth - 1 + (moves[ply][i].count ? 1 : 0), ply + 1);
        unmake_move(&moves[ply][i], &u);
        if (value > best) best = value;
    }
    return best;
}

static int oracle_root(int depth)
{
    int i, value, best = -INFINITY_SCORE;
    Undo u;

    generate_moves(0);
    for (i = 0; i < move_count[0]; ++i) {
        make_move(&moves[0][i], &u);
        value = -oracle(depth - 1, 1);
        unmake_move(&moves[0][i], &u);
        if (value > best) best = value;
    }
    return best;
}

static void oracle_case(const char *fixture, int depth, const char *name)
{
    Move m;
    Undo u;
    int expected;

    load_board(fixture);
    eval_white = evaluate_white();
    expected = oracle_root(depth);
    check(choose_move(&m, depth) && completed_depth == depth
          && search_score == expected, name);
    make_move(&m, &u);
    check(-oracle(depth - 1, 1) == expected,
          "chosen move realizes the oracle score");
    unmake_move(&m, &u);
}

static void search_tests(void)
{
    Move m;
    unsigned char before[POSITION_BYTES], after[POSITION_BYTES];
    int depth;

    new_position();
    for (depth = 1; depth <= 3; ++depth) search_restoration(depth);
    load_board(CHAIN_POS);
    search_restoration(3);
    load_board(SIGNBUG_POS);
    search_restoration(2);

    oracle_case(START_POS, 2, "alpha-beta equals independent minimax oracle");
    oracle_case(CHAIN_POS, 2, "oracle agrees through a forced chain");
    oracle_case(SIGNBUG_POS, 3, "oracle agrees after a capture sequence");

    load_board(CHAIN_POS);
    node_count = 0;
    nodes_until_poll = SEARCH_POLL_NODES;
    search_stopped = 0;
    check(generate_moves(0) == 1, "horizon fixture has a forced capture");
    memcpy(&m, &moves[0][0], sizeof(Move));
    {
        Undo u;
        int expected;
        make_move(&m, &u);
        expected = generate_moves(1) == 0 ? MATE_SCORE - 2
            : (side > 0 ? -eval_white : eval_white);
        unmake_move(&m, &u);
        check(minimax(0, 1, -INFINITY_SCORE, INFINITY_SCORE) == expected,
              "horizon searches the forced capture");
    }

    /* Cancellation mid-search: the poll boundary stops the iteration in
     * progress at exactly SEARCH_POLL_NODES nodes; completed iterations
     * keep their result and every made move is unmade. */
    new_position();
    position_key(before);
    test_abort = 1;
    check(choose_move(&m, 3) && search_stopped
          && node_count == SEARCH_POLL_NODES,
          "search cancellation stops at the poll boundary");
    test_abort = 0;
    position_key(after);
    check(memcmp(before, after, POSITION_BYTES) == 0,
          "search cancellation restores position");

    /* The exact node cap stops the search without changing the position. */
    node_count = NODE_LIMIT - 1;
    search_stopped = 0;
    minimax(1, 1, -INFINITY_SCORE, INFINITY_SCORE);
    position_key(after);
    check(search_stopped && node_count == NODE_LIMIT
          && memcmp(before, after, POSITION_BYTES) == 0,
          "exact node cap stops search without changing position");

    /* Unsafe depths are rejected. */
    check(!choose_move(&m, MAX_DEPTH + 1) && engine_failed,
          "reject unsafe search depth");
    check(!choose_move(&m, 0) && engine_failed, "reject zero search depth");
    puts("CHECKERS minimax, blockade and restoration PASS");
}

static void opening_reply_tests(void)
{
    static Move white[MAX_MOVES];
    Move m;
    Undo u;
    int i, count;

    new_position();
    check(!opening_reply(&m), "no opening reply for White");
    count = generate_moves(0);
    check(count == 7, "White opening count");
    memcpy(white, moves[0], count * sizeof(Move));
    for (i = 0; i < count; ++i) {
        new_position();
        make_move(&white[i], &u);
        record_position();
        check(opening_reply(&m), "legal reply to every White opening");
        make_move(&m, &u);
        record_position();
        check(!opening_reply(&m), "no reply after the first move");
    }
}

int main(void)
{
    opening_reply_tests();
    perft_tests();
    rule_tests();
    eval_tests();
    search_tests();
    printf("CHECKERS tests: %d failures\n", failures);
    return failures ? 1 : 0;
}
