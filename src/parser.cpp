// bcomp/parser.cpp — Analizador de lenguaje B

#include "bcomp/parser.hpp"
#include <cstdio>
#include <cstring>

// ── Tabla de potencia de enlace para el analizador Pratt ─────────────────────────────────────
int Parser::lbp(TK t) noexcept {
    switch (t) {
        // Tarea (original B: =op)
        case TK::Eq: case TK::EqPlus:  case TK::EqMinus:
        case TK::EqStar: case TK::EqSlash: case TK::EqPercent:
        case TK::EqAmp:  case TK::EqPipe:  case TK::EqCaret:
        case TK::EqLtLt: case TK::EqGtGt:   return  2;
        case TK::Question:               return  4;  // ternario?:
        case TK::PipePipe:               return  6;  // ||
        case TK::AmpAmp:                 return  8;  // &&
        case TK::Pipe:                   return 10;  // |
        case TK::Caret:                  return 12;  // ^
        case TK::Amp:                    return 14;  // &
        case TK::EqEq: case TK::BangEq: return 16;  // == !=
        case TK::Lt: case TK::Gt:
        case TK::LtEq: case TK::GtEq:   return 18;  // < > <= >=
        case TK::LtLt: case TK::GtGt:   return 20;  // << >>
        case TK::Plus: case TK::Minus:   return 22;  // + -
        case TK::Star: case TK::Slash:
        case TK::Percent:                return 24;  // * / %
        // Sufijo
        case TK::PlusPlus:
        case TK::MinusMinus:             return 28;  // x++ x--
        case TK::LBrack:                 return 28;  // x[yo]
        case TK::LParen:                 return 28;  // F(...)
        default:                         return  0;
    }
}

bool Parser::is_right_assoc(TK t) noexcept {
    return tk_is_assign(t) || t == TK::Question;
}

// ── Fábrica de nodos ─────────────────────────────── ───────────────────────────────
Node* Parser::make(NK kind, uint32_t line) noexcept {
    Node* n = arena_->alloc<Node>();
    n->kind = kind;
    n->line = line;
    return n;
}

// ── inicio ────────────────────────────────── ───────────────────────────────────
void Parser::init(Lexer* lex, Arena* arena) noexcept {
    lex_   = lex;
    arena_ = arena;
}

// ── parse_program ────────────────────────────── ───────────────────────────────
// programa = definición*
StmtList* Parser::parse_program() noexcept {
    StmtList  head{};
    StmtList* tail = &head;
    while (!at_eof()) {
        Node* def = parse_definition();
        if (!def) { // recuperación de error: pasar al siguiente punto y coma o }
            while (!at_eof() && peek_kind() != TK::Semi &&
                   peek_kind() != TK::RBrace)
                consume();
            bool advanced = eat(TK::Semi);
            if (!advanced && !at_eof()) consume();
            continue;
        }
        auto* sl = arena_->alloc<StmtList>();
        sl->stmt = def;
        tail->next = sl;
        tail = sl;
    }
    return head.next;
}

// ── parse_definition ───────────────────────
Node* Parser::parse_definition() noexcept {
    if (at_eof()) return nullptr;
    uint32_t ln = lex_->line();

    // extrn también está permitido en el nivel superior: nombre extrn, nombre2;
    if (at(TK::KwExtrn)) {
        consume();
        return parse_extrn_decl();
    }

    // Debe comenzar con un identificador (nombre de función o nombre de variable)
    if (!at(TK::Ident)) {
        Token bad = lex_->peek();
        char buf[160];
        if (bad.kind == TK::Eof) {
            std::snprintf(buf, sizeof(buf), "expected a name at top level, found end of file");
        } else {
            std::snprintf(buf, sizeof(buf),
                          "expected a name at top level, found %s", tk_name(bad.kind));
        }
        uint32_t len = (uint32_t)bad.lexeme.size();
        if (len == 0) len = 1;
        Diag::error(bad.line, bad.col, len, buf);
        return nullptr;
    }
    Token name_tok = consume();
    const char* name = arena_->alloc_bytes(name_tok.lexeme.size() + 1);
    std::memcpy(const_cast<char*>(name), name_tok.lexeme.data(), name_tok.lexeme.size());

    // definición de función: nombre (params) stmt
    if (eat(TK::LParen)) {
        return parse_func_def(name, ln);
    }
    // definición de vector: nombre [ [tamaño] ] ivals* ;
    if (eat(TK::LBrack)) {
        return parse_global_vec(name, ln);
    }
    // definición escalar/variable: nombre [ival];
    return parse_global_var(name, ln);
}

// nombre (parámetros) stmt
Node* Parser::parse_func_def(const char* name, uint32_t ln) noexcept {
    Node* n = make(NK::FuncDef, ln);
    n->func_def.name = name;
    n->func_def.params = parse_param_list();
    // contar parámetros
    int cnt = 0;
    for (ParamList* p = n->func_def.params; p; p = p->next) ++cnt;
    n->func_def.n_params = cnt;
    expect(TK::RParen);
    n->func_def.body = parse_stmt();
    return n;
}

// nombre [ [tamaño] ] valores* ;
Node* Parser::parse_global_vec(const char* name, uint32_t ln) noexcept {
    Node* n = make(NK::GlobalVec, ln);
    n->global_vec.name = name;
    n->global_vec.size = -1;
    if (!at(TK::RBrack)) {
        n->global_vec.size = (int)parse_constant();
    }
    expect(TK::RBrack);
    n->global_vec.ivals = parse_ival_list();
    expect(TK::Semi);
    return n;
}

// nombre [ival];
Node* Parser::parse_global_var(const char* name, uint32_t ln) noexcept {
    Node* n = make(NK::GlobalVar, ln);
    n->global_var.name = name;
    n->global_var.ivals = parse_ival_list();
    expect(TK::Semi);
    return n;
}

// ── parse_ival_list ─────────────────
IvalList* Parser::parse_ival_list() noexcept {
    IvalList  head{};
    IvalList* tail = &head;
    while (!at(TK::Semi) && !at(TK::RBrace) && !at_eof()) {
        auto* iv = arena_->alloc<IvalList>();
        if (at(TK::Ident)) {
            Token t = consume();
            iv->is_name = true;
            iv->name    = arena_->alloc_bytes(t.lexeme.size() + 1);
            std::memcpy(const_cast<char*>(iv->name), t.lexeme.data(), t.lexeme.size());
        } else if (at(TK::IntLit) || at(TK::CharLit)) {
            iv->val = consume().ival;
        } else {
            break;
        }
        tail->next = iv; tail = iv;
    }
    return head.next;
}

// ── parse_constant ──────────────────────────────────
bword_t Parser::parse_constant() noexcept {
    if (at(TK::IntLit) || at(TK::CharLit))
        return consume().ival;
    Token bad = lex_->peek();
    char buf[160];
    if (bad.kind == TK::Eof) {
        std::snprintf(buf, sizeof(buf), "expected a constant, found end of file");
    } else if (bad.kind == TK::Ident) {
        int n = (int)bad.lexeme.size();
        if (n > 40) n = 40;
        std::snprintf(buf, sizeof(buf),
                      "expected a constant, found identifier '%.*s'", n, bad.lexeme.data());
    } else {
        std::snprintf(buf, sizeof(buf), "expected a constant, found %s", tk_name(bad.kind));
    }
    uint32_t len = (uint32_t)bad.lexeme.size();
    if (len == 0) len = 1;
    Diag::error(bad.line, bad.col, len, buf);
    return 0;
}

// ── parse_param_list ──────────────────────────── ─────────────────────────────
ParamList* Parser::parse_param_list() noexcept {
    ParamList  head{};
    ParamList* tail = &head;
    while (!at(TK::RParen) && !at_eof()) {
        if (!at(TK::Ident)) break;
        Token t = consume();
        auto* p = arena_->alloc<ParamList>();
        p->name = arena_->alloc_bytes(t.lexeme.size() + 1);
        std::memcpy(const_cast<char*>(p->name), t.lexeme.data(), t.lexeme.size());
        tail->next = p; tail = p;
        if (!eat(TK::Comma)) break;
    }
    return head.next;
}

// ── parse_stmt ──────────────────────────────── ────────────────────────────────
Node* Parser::parse_stmt() noexcept {
    uint32_t ln = lex_->line();

    switch (peek_kind()) {
        case TK::LBrace:   return parse_block();
        case TK::KwAuto:   consume(); return parse_auto_decl();
        case TK::KwExtrn:  consume(); return parse_extrn_decl();
        case TK::KwIf:     consume(); return parse_if_stmt();
        case TK::KwWhile:  consume(); return parse_while_stmt();
        case TK::KwFor:    consume(); return parse_for_stmt();
        case TK::KwSwitch: consume(); return parse_switch_stmt();
        case TK::KwCase:   consume(); return parse_case_stmt();
        case TK::KwDefault: {
            consume();
            Node* n = make(NK::DefaultStmt, ln);
            expect(TK::Colon);
            n->default_stmt.stmt = parse_stmt();
            return n;
        }
        case TK::KwGoto:   consume(); return parse_goto_stmt();
        case TK::KwReturn: consume(); return parse_return_stmt();
        case TK::KwBreak: {
            consume();
            expect(TK::Semi);
            return make(NK::BreakStmt, ln);
        }
        case TK::Semi: {
            consume();
            Node* n = make(NK::ExprStmt, ln);
            n->expr_stmt.expr = nullptr;
            return n;
        }
        default: {
            // Podría ser etiqueta o expresión.
            if (at(TK::Ident)) {
                // Mire dos tokens más adelante: si el siguiente es ':', es una etiqueta
                Token t = consume(); // consumir identidad
                if (eat(TK::Colon)) {
                    // etiqueta: stmt
                    Node* n = make(NK::Label, ln);
                    char* nb = arena_->alloc_bytes(t.lexeme.size() + 1);
                    std::memcpy(nb, t.lexeme.data(), t.lexeme.size());
                    n->label.name = nb;
                    n->label.stmt = parse_stmt();
                    return n;
                }
                // De lo contrario, vuelva a analizar ident como expresión.
                Node* id = make(NK::Ident, ln);
                char* nb = arena_->alloc_bytes(t.lexeme.size() + 1);
                std::memcpy(nb, t.lexeme.data(), t.lexeme.size());
                id->ident.name = nb;
                // Continuar analizando como lo indica el poder vinculante 0
                Node* expr = parse_led(id, 0);
                expect(TK::Semi);
                Node* n = make(NK::ExprStmt, ln);
                n->expr_stmt.expr = expr;
                return n;
            }
            // declaración de expresión
            Node* expr = parse_expr(0);
            expect(TK::Semi);
            Node* n = make(NK::ExprStmt, ln);
            n->expr_stmt.expr = expr;
            return n;
        }
    }
}

// ── parse_block ───────────────────────── ─────────────────────────
Node* Parser::parse_block() noexcept {
    uint32_t ln = lex_->line();
    expect(TK::LBrace);
    Node* n = make(NK::Block, ln);
    StmtList  head{};
    StmtList* tail = &head;
    while (!at(TK::RBrace) && !at_eof()) {
        auto* sl = arena_->alloc<StmtList>();
        sl->stmt = parse_stmt();
        tail->next = sl; tail = sl;
    }
    expect(TK::RBrace);
    n->block.stmts = head.next;
    return n;
}

// ── parse_auto_decl — nombre automático[tamaño] [ival], ...; ──────────────────────────
Node* Parser::parse_auto_decl() noexcept {
    uint32_t ln = lex_->line();
    Node* n = make(NK::AutoDecl, ln);
    AutoItem  head{};
    AutoItem* tail = &head;
    do {
        if (!at(TK::Ident)) break;
        Token t = consume();
        auto* item = arena_->alloc<AutoItem>();
        item->name = arena_->alloc_bytes(t.lexeme.size() + 1);
        std::memcpy(const_cast<char*>(item->name), t.lexeme.data(), t.lexeme.size());
        item->vec_size = -1;
        if (eat(TK::LBrack)) {
            if (!at(TK::RBrack))
                item->vec_size = (int)parse_constant();
            else
                item->vec_size = 0;
            expect(TK::RBrack);
        }
        // ival opcional (inicializador escalar)
        if (at(TK::IntLit) || at(TK::CharLit))
            item->ival = consume().ival;
        tail->next = item; tail = item;
    } while (eat(TK::Comma));
    expect(TK::Semi);
    n->auto_decl.items = head.next;

    return n;
}

// ── parse_extrn_decl ───────────────────────────────
Node* Parser::parse_extrn_decl() noexcept {
    uint32_t ln = lex_->line();
    Node* n = make(NK::ExtrnDecl, ln);
    const char* names[kMaxParams];
    int cnt = 0;
    do {
        if (!at(TK::Ident)) break;
        Token t = consume();
        if (cnt < (int)kMaxParams) {
            char* nb = arena_->alloc_bytes(t.lexeme.size() + 1);
            std::memcpy(nb, t.lexeme.data(), t.lexeme.size());
            names[cnt++] = nb;
        }
    } while (eat(TK::Comma));
    expect(TK::Semi);
    n->extrn_decl.count = cnt;
    n->extrn_decl.names = arena_->alloc<const char*>(cnt);
    for (int i = 0; i < cnt; ++i)
        n->extrn_decl.names[i] = names[i];
    return n;
}

// ── parse_if_stmt ────────────────────────────── ───────────────────────────────
Node* Parser::parse_if_stmt() noexcept {
    uint32_t ln = lex_->line();
    Node* n = make(NK::IfStmt, ln);
    expect(TK::LParen);
    n->if_stmt.cond = parse_expr(0);
    expect(TK::RParen);
    n->if_stmt.then_ = parse_stmt();
    n->if_stmt.else_ = nullptr;
    if (eat(TK::KwElse))
        n->if_stmt.else_ = parse_stmt();
    return n;
}

// ── parse_ while_stmt ───────────────────────────── ─────────────────────────────
Node* Parser::parse_while_stmt() noexcept {
    uint32_t ln = lex_->line();
    Node* n = make(NK::WhileStmt, ln);
    expect(TK::LParen);
    n->while_stmt.cond = parse_expr(0);
    expect(TK::RParen);
    n->while_stmt.body = parse_stmt();
    return n;
}

// ── parse_for_stmt — para ([inicio]; [cond]; [paso]) cuerpo ───────────────────
Node* Parser::parse_for_stmt() noexcept {
    uint32_t ln = lex_->line();
    Node* n = make(NK::ForStmt, ln);
    expect(TK::LParen);
    n->for_stmt.init = at(TK::Semi) ? nullptr : parse_expr(0);
    expect(TK::Semi);
    n->for_stmt.cond = at(TK::Semi) ? nullptr : parse_expr(0);
    expect(TK::Semi);
    n->for_stmt.step = at(TK::RParen) ? nullptr : parse_expr(0);
    expect(TK::RParen);
    n->for_stmt.body = parse_stmt();
    return n;
}

// ── parse_switch_stmt ──────────────────────────── ─────────────────────────────
Node* Parser::parse_switch_stmt() noexcept {
    uint32_t ln = lex_->line();
    Node* n = make(NK::SwitchStmt, ln);
    expect(TK::LParen);
    n->switch_stmt.expr = parse_expr(0);
    expect(TK::RParen);
    n->switch_stmt.body = parse_stmt();
    return n;
}

// ── parse_case_stmt — constante de caso: stmt ────────────────────────────────────
Node* Parser::parse_case_stmt() noexcept {
    uint32_t ln = lex_->line();
    Node* n = make(NK::CaseStmt, ln);
    n->case_stmt.val = parse_constant();
    expect(TK::Colon);
    n->case_stmt.stmt = parse_stmt();
    return n;
}

// ── parse_goto_stmt — ir a expr; ────────────────────── ──────────────────────
Node* Parser::parse_goto_stmt() noexcept {
    uint32_t ln = lex_->line();
    Node* n = make(NK::GotoStmt, ln);
    n->goto_stmt.name = nullptr;
    n->goto_stmt.expr = nullptr;

    if (at(TK::Ident)) {
        // Peek: si el identificador va seguido de ';' es una GOTO simple.
        Token t = consume();
        if (at(TK::Semi)) {
            // GOTO simple;
            char* nb = arena_->alloc_bytes(t.lexeme.size() + 1);
            std::memcpy(nb, t.lexeme.data(), t.lexeme.size());
            n->goto_stmt.name = nb;
        } else {
            // GOTO computado: la identificación es el comienzo de una expresión.
            Node* id = make(NK::Ident, ln);
            char* nb = arena_->alloc_bytes(t.lexeme.size() + 1);
            std::memcpy(nb, t.lexeme.data(), t.lexeme.size());
            id->ident.name = nb;
            n->goto_stmt.expr = parse_led(id, 0);
        }
    } else {
        // La expresión comienza con algo distinto de un identificador.
        n->goto_stmt.expr = parse_expr(0);
    }
    expect(TK::Semi);
    return n;
}

// ── parse_return_stmt — devolver [expr]; ──────────────────────────────────────
Node* Parser::parse_return_stmt() noexcept {
    uint32_t ln = lex_->line();
    Node* n = make(NK::ReturnStmt, ln);
    n->return_stmt.expr = nullptr;
    if (!at(TK::Semi)) {
        bool has_paren = eat(TK::LParen);
        n->return_stmt.expr = parse_expr(0);
        if (has_paren) expect(TK::RParen);
    }
    expect(TK::Semi);
    return n;
}

// ── parse_arg_list — expresiones separadas por comas ──────────────────────────────
ArgList* Parser::parse_arg_list() noexcept {
    ArgList  head{};
    ArgList* tail = &head;
    while (!at(TK::RParen) && !at_eof()) {
        auto* a = arena_->alloc<ArgList>();
        a->expr = parse_expr(0);
        tail->next = a; tail = a;
        if (!eat(TK::Comma)) break;
    }
    return head.next;
}

// ── Analizador Pratt ─────────────────────────────── ───────────────────────────────
Node* Parser::parse_expr(int min_bp) noexcept {
    Node* left = parse_nud();
    if (!left) return nullptr;
    return parse_led(left, min_bp);
}

Node* Parser::parse_led(Node* left, int min_bp) noexcept {
    while (true) {
        TK op = peek_kind();
        int bp = lbp(op);
        if (bp <= min_bp) break;

        uint32_t ln = lex_->line();

        // Operadores de sufijo
        if (op == TK::PlusPlus || op == TK::MinusMinus) {
            consume();
            Node* n = make(op == TK::PlusPlus ? NK::PostInc : NK::PostDec, ln);
            n->unary.op      = op;
            n->unary.operand = left;
            left = n;
            continue;
        }
        if (op == TK::LBrack) {
            consume();
            Node* n = make(NK::Index, ln);
            n->index.base = left;
            n->index.idx  = parse_expr(0);
            expect(TK::RBrack);
            left = n;
            continue;
        }
        if (op == TK::LParen) {
            consume();
            Node* n = make(NK::Call, ln);
            n->call.func   = left;
            n->call.args   = parse_arg_list();
            int cnt = 0;
            for (ArgList* a = n->call.args; a; a = a->next) ++cnt;
            n->call.n_args = cnt;
            expect(TK::RParen);
            left = n;
            continue;
        }
        // ¿Ternario?:
        if (op == TK::Question) {
            consume();
            Node* n = make(NK::Ternary, ln);
            n->ternary.cond  = left;
            n->ternary.then_ = parse_expr(0);
            expect(TK::Colon);
            n->ternary.else_ = parse_expr(bp - 1);
            left = n;
            continue;
        }
        // Asignación (asociativo derecho)
        if (tk_is_assign(op)) {
            consume();
            Node* n = make(NK::Assign, ln);
            n->binary.op  = op;
            n->binary.lhs = left;
            n->binary.rhs = parse_expr(bp - 1); // asociación derecha: bp-1
            left = n;
            continue;
        }
        // binario regular
        consume();
        Node* n = make(NK::Binary, ln);
        n->binary.op  = op;
        n->binary.lhs = left;
        n->binary.rhs = parse_expr(is_right_assoc(op) ? bp - 1 : bp);
        left = n;
    }
    return left;
}

Node* Parser::parse_nud() noexcept {
    uint32_t ln = lex_->line();
    TK t = peek_kind();

    switch (t) {
        // Literal entero
        case TK::IntLit: {
            Token tok = consume();
            Node* n = make(NK::IntLit, ln);
            n->ival = tok.ival;
            return n;
        }
        // Carácter literal
        case TK::CharLit: {
            Token tok = consume();
            Node* n = make(NK::CharLit, ln);
            n->ival = tok.ival;
            return n;
        }
        // Literal de cadena
        case TK::StrLit: {
            Token tok = consume();
            Node* n = make(NK::StrLit, ln);
            n->str.str_idx = (uint32_t)tok.ival;
            return n;
        }
        // Identificador
        case TK::Ident: {
            Token tok = consume();
            Node* n = make(NK::Ident, ln);
            char* nb = arena_->alloc_bytes(tok.lexeme.size() + 1);
            std::memcpy(nb, tok.lexeme.data(), tok.lexeme.size());
            n->ident.name = nb;
            return n;
        }
        // expresión agrupada
        case TK::LParen: {
            consume();
            Node* inner = parse_expr(0);
            expect(TK::RParen);
            return inner;
        }
        // Prefijo ++x
        case TK::PlusPlus: {
            consume();
            Node* n = make(NK::PreInc, ln);
            n->unary.op      = TK::PlusPlus;
            n->unary.operand = parse_expr(26); // más alto que postfix
            return n;
        }
        // Prefijo --x
        case TK::MinusMinus: {
            consume();
            Node* n = make(NK::PreDec, ln);
            n->unary.op      = TK::MinusMinus;
            n->unary.operand = parse_expr(26);
            return n;
        }
        // menos unario
        case TK::Minus: {
            consume();
            Node* n = make(NK::Negate, ln);
            n->unary.op      = TK::Minus;
            n->unary.operand = parse_expr(26);
            return n;
        }
        // NO lógico
        case TK::Bang: {
            consume();
            Node* n = make(NK::Not, ln);
            n->unary.op      = TK::Bang;
            n->unary.operand = parse_expr(26);
            return n;
        }
        // Complemento un poco un poco
        case TK::Tilde: {
            consume();
            Node* n = make(NK::Compl, ln);
            n->unary.op      = TK::Tilde;
            n->unary.operand = parse_expr(26);
            return n;
        }
        // Desreferencia *x
        case TK::Star: {
            consume();
            Node* n = make(NK::Deref, ln);
            n->unary.op      = TK::Star;
            n->unary.operand = parse_expr(26);
            return n;
        }
        // Dirección de &x
        case TK::Amp: {
            consume();
            Node* n = make(NK::AddrOf, ln);
            n->unary.op      = TK::Amp;
            n->unary.operand = parse_expr(26);
            return n;
        }
        default: {
            Token bad = lex_->peek();
            if (bad.kind != TK::Error) {
                char buf[100];
                if (bad.kind == TK::Eof) {
                    std::snprintf(buf, sizeof(buf), "unexpected end of file in expression");
                } else {
                    std::snprintf(buf, sizeof(buf), "unexpected %s in expression", tk_name(t));
                }
                uint32_t len = (uint32_t)bad.lexeme.size();
                if (len == 0) len = 1;
                Diag::error(bad.line, bad.col, len, buf);
            }
            if (bad.kind != TK::Eof) consume();
            return nullptr;
        }
    }
}