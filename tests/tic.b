/* tictac.b — Tres en Raya: Jugador (X) vs CPU (O)  */

board[9];

printboard() {
    extrn board, putchar;
    auto i;
    putchar('*n');
    i = 0;
    while (i < 9) {
        putchar(' ');
        putchar(board[i]);
        putchar(' ');
        if ((i+1)%3 == 0) {
            putchar('*n');
            if (i < 6) {
                putchar('-');
                putchar('-');
                putchar('-');
                putchar('+');
                putchar('-');
                putchar('-');
                putchar('-');
                putchar('+');
                putchar('-');
                putchar('-');
                putchar('-');
                putchar('*n');
            }
        } else {
            putchar('|');
        }
        i++;
    }
    putchar('*n');
}

checkwin(p) {
    extrn board;
    if (board[0]==p & board[1]==p & board[2]==p) return(1);
    if (board[3]==p & board[4]==p & board[5]==p) return(1);
    if (board[6]==p & board[7]==p & board[8]==p) return(1);
    if (board[0]==p & board[3]==p & board[6]==p) return(1);
    if (board[1]==p & board[4]==p & board[7]==p) return(1);
    if (board[2]==p & board[5]==p & board[8]==p) return(1);
    if (board[0]==p & board[4]==p & board[8]==p) return(1);
    if (board[2]==p & board[4]==p & board[6]==p) return(1);
    return(0);
}

full() {
    extrn board;
    auto i;
    i = 0;
    while (i < 9) {
        if (board[i] == '.') return(0);
        i++;
    }
    return(1);
}

minimax(depth, ismax) {
    extrn board;
    auto i, best, score;

    if (checkwin('O')) return(10 - depth);
    if (checkwin('X')) return(depth - 10);
    if (full())        return(0);

    if (ismax) {
        best = -99;
        i = 0;
        while (i < 9) {
            if (board[i] == '.') {
                board[i] = 'O';
                score = minimax(depth+1, 0);
                board[i] = '.';
                if (score > best) best = score;
            }
            i++;
        }
        return(best);
    }

    best = 99;
    i = 0;
    while (i < 9) {
        if (board[i] == '.') {
            board[i] = 'X';
            score = minimax(depth+1, 1);
            board[i] = '.';
            if (score < best) best = score;
        }
        i++;
    }
    return(best);
}

cpumove() {
    extrn board;
    auto i, best, score, move;
    best = -99;
    move = 0;
    i = 0;
    while (i < 9) {
        if (board[i] == '.') {
            board[i] = 'O';
            score = minimax(0, 0);
            board[i] = '.';
            if (score > best) {
                best = score;
                move = i;
            }
        }
        i++;
    }
    board[move] = 'O';
}

printguide() {
    extrn printf;
    printf(" 1 | 2 | 3 *n");
    printf("---+---+---*n");
    printf(" 4 | 5 | 6 *n");
    printf("---+---+---*n");
    printf(" 7 | 8 | 9 *n*n");
}

main() {
    extrn board, printf, getchar;
    auto i, c, move;

    i = 0;
    while (i < 9) {
        board[i] = '.';
        i++;
    }
    
    printf("=================================*n");
    printf("           TRES EN RAYA          *n");
    printf("=================================*n");
    printf("  Jugador = X     CPU = O*n*n");
    printf("Referencia de posiciones:*n");
    printguide();

    while (1) {
        printboard();

        if (checkwin('O')) { printf("*** CPU GANA! ***`*n"); return(0); }
        if (checkwin('X')) { printf("*** JUGADOR GANA! ***`*n"); return(0); }
        if (full())        { printf("*** EMPATE! ***`*n"); return(0); }

        printf("Tu movimiento (1-9): ");
        c = getchar();

        /* ignorar newline y espacios */
        while (c == '*n' | c == ' ' | c == '*r') c = getchar();

        move = c - '1';

        if (move < 0 | move > 8) {
            printf("Posicion invalida. Usa 1-9.*n");
        } else if (board[move] != '.') {
            printf("Casilla ocupada!*n");
        } else {
            board[move] = 'X';
            if (!checkwin('X') & !full()) {
                printf("CPU pensando...*n");
                cpumove();
            }
        }
    }
}
