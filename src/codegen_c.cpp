// bcomp/codegen_c.cpp: backend del transpilador C89 para B.

#include "bcomp/codegen_c.hpp"
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <cstdlib>

// ── salida de bajo nivel ───────────────────────────── ─────────────────────────────
void CodegenC::out(const char* s) noexcept  { std::fputs(s, out_); }
void CodegenC::outf(const char* fmt, ...) noexcept {
    va_list ap; va_start(ap, fmt); std::vfprintf(out_, fmt, ap); va_end(ap);
}
void CodegenC::indent(int n) noexcept { for (int i=0;i<n*4;++i) std::fputc(' ', out_); }

// ── reg_local ────────────────────────────── ──────────────────────────────
void CodegenC::reg_local(const char* name) noexcept {
    if (n_locals_ < (int)kMaxSymbols) locals_[n_locals_++] = name;
}
void CodegenC::clear_locals() noexcept { n_locals_ = 0; }
bool CodegenC::is_local(const char* name) const noexcept {
    for (int i = 0; i < n_locals_; ++i)
        if (std::strcmp(locals_[i], name) == 0) return true;
    return false;
}

// ── c_name — prefija los nombres B con 'b_' para evitar conflictos con las palabras clave C ─────────────
const char* CodegenC::c_name(const char* b_name) noexcept {
    // Mantenga los nombres que comienzan con __ (tiempo de ejecución) tal como están
    if (b_name[0] == '_' && b_name[1] == '_') return b_name;
    std::snprintf(name_buf_, sizeof(name_buf_), "b_%s", b_name);
    return name_buf_;
}

// ── asignar_op_str — Asignación compuesta B -> Operador C ───────────────────────
const char* CodegenC::assign_op_str(TK op) noexcept {
    switch (op) {
        case TK::EqPlus:    return "+=";
        case TK::EqMinus:   return "-=";
        case TK::EqStar:    return "*=";
        case TK::EqSlash:   return "/=";
        case TK::EqPercent: return "%=";
        case TK::EqAmp:     return "&=";
        case TK::EqPipe:    return "|=";
        case TK::EqCaret:   return "^=";
        case TK::EqLtLt:    return "<<=";
        case TK::EqGtGt:    return ">>=";
        default:            return "=";
    }
}

// ── Escáner de destino de llamada ─────────────────────────── ────────────────────────────
bool CodegenC::is_call_target(const char* name) const noexcept {
    for (int i = 0; i < n_call_targets_; ++i)
        if (std::strcmp(call_targets_[i], name) == 0) return true;
    return false;
}

void CodegenC::scan_call_targets(StmtList* defs) noexcept {
    n_call_targets_ = 0;
    for (StmtList* sl = defs; sl; sl = sl->next) {
        Node* n = sl->stmt;
        if (!n) continue;
        if (n->kind == NK::FuncDef) scan_call_targets_stmt(n->func_def.body);
        // Las declaraciones globales/extrn no contienen expresiones para escanear.
    }
}

void CodegenC::scan_call_targets_stmt(Node* n) noexcept {
    if (!n) return;
    switch (n->kind) {
        case NK::Block:
            for (StmtList* sl = n->block.stmts; sl; sl = sl->next)
                scan_call_targets_stmt(sl->stmt);
            break;
        case NK::ExprStmt:       scan_call_targets_expr(n->expr_stmt.expr); break;
        case NK::IfStmt:
            scan_call_targets_expr(n->if_stmt.cond);
            scan_call_targets_stmt(n->if_stmt.then_);
            scan_call_targets_stmt(n->if_stmt.else_);
            break;
        case NK::WhileStmt:
            scan_call_targets_expr(n->while_stmt.cond);
            scan_call_targets_stmt(n->while_stmt.body);
            break;
        case NK::ForStmt:
            scan_call_targets_expr(n->for_stmt.init);
            scan_call_targets_expr(n->for_stmt.cond);
            scan_call_targets_expr(n->for_stmt.step);
            scan_call_targets_stmt(n->for_stmt.body);
            break;
        case NK::SwitchStmt:
            scan_call_targets_expr(n->switch_stmt.expr);
            scan_call_targets_stmt(n->switch_stmt.body);
            break;
        case NK::CaseStmt:    scan_call_targets_stmt(n->case_stmt.stmt); break;
        case NK::DefaultStmt: scan_call_targets_stmt(n->default_stmt.stmt); break;
        case NK::ReturnStmt:  scan_call_targets_expr(n->return_stmt.expr); break;
        case NK::GotoStmt:    scan_call_targets_expr(n->goto_stmt.expr); break;
        case NK::Label:       scan_call_targets_stmt(n->label.stmt); break;
        default: break; // AutoDecl, ExtrnDecl, BreakStmt: nada que escanear
    }
}

void CodegenC::scan_call_targets_expr(Node* n) noexcept {
    if (!n) return;
    switch (n->kind) {
        case NK::Call:
            if (n->call.func && n->call.func->kind == NK::Ident && n_call_targets_ < kMaxCallTargets)
                call_targets_[n_call_targets_++] = n->call.func->ident.name;
            scan_call_targets_expr(n->call.func);
            for (ArgList* a = n->call.args; a; a = a->next)
                scan_call_targets_expr(a->expr);
            break;
        case NK::Binary:   scan_call_targets_expr(n->binary.lhs); scan_call_targets_expr(n->binary.rhs); break;
        case NK::Unary:
        case NK::Negate: case NK::Not: case NK::Compl:
        case NK::Deref:  case NK::AddrOf:
        case NK::PreInc: case NK::PreDec: case NK::PostInc: case NK::PostDec:
            scan_call_targets_expr(n->unary.operand);
            break;
        case NK::Ternary:
            scan_call_targets_expr(n->ternary.cond);
            scan_call_targets_expr(n->ternary.then_);
            scan_call_targets_expr(n->ternary.else_);
            break;
        case NK::Assign:
            scan_call_targets_expr(n->binary.lhs);
            scan_call_targets_expr(n->binary.rhs);
            break;
        case NK::Index:
            scan_call_targets_expr(n->index.base);
            scan_call_targets_expr(n->index.idx);
            break;
        default: break; // IntLit, CharLit, StrLit, Ident: sin subexpresiones
    }
}

// ── emitir_programa ─────────────────────────────── ───────────────────────────────
bool CodegenC::emit_program(StmtList* defs, Lexer* lex,
                             const CodegenOpts& opts) noexcept {
    (void)opts;
    scan_call_targets(defs);
    emit_header(opts);
    emit_string_table(lex);
    emit_forward_decls(defs);

    // Emitir todas las definiciones
    for (StmtList* sl = defs; sl; sl = sl->next) {
        Node* n = sl->stmt;
        if (!n) continue;
        if (n->kind == NK::FuncDef)   { emit_func(n);   out("\n"); }
        else                          { emit_global(n);  }
    }

    // Emitir el contenedor main() si el usuario definió main()
    if (has_main_) {
        out("\nint main(int argc, char** argv) {\n");
        out("    (void)argc; (void)argv;\n");
        out("    brt_init();\n");
        out("    return (int)b_main(0);\n");
        out("}\n");
    }
    return Diag::ok();
}

// ── emit_header ─────────────────────────────── ────────────────────────────────
void CodegenC::emit_header(const CodegenOpts& opts) noexcept {
    out("/* Generated by bcomp — B language compiler */\n");
    out("/* Do not edit manually. */\n\n");
    out("#if defined(_WIN64) || defined(__x86_64__) || defined(__aarch64__) || defined(__LP64__)\n");
    out("  typedef long long          bword_t;\n");
    out("  typedef unsigned long long ubword_t;\n");
    out("#else\n");
    out("  typedef int                bword_t;\n");
    out("  typedef unsigned int       ubword_t;\n");
    out("#endif\n\n");
    out("#include \"brt.h\"\n\n");
    outf("/* word size: %d bits */\n\n", opts.word_bits);
}

// ── emit_string_table ──────────────────────────── ─────────────────────────────
void CodegenC::emit_string_table(Lexer* lex) noexcept {
    uint32_t cnt = lex->string_count();
    if (cnt == 0) return;
    out("/* --- String literals --- */\n");
    for (uint32_t i = 0; i < cnt; ++i) {
        const char* s = lex->get_string(i);
        outf("static const char b_str_%u[] = \"", i);
        // Emitir cada byte como un escape C
        for (const char* p = s; *p; ++p) {
            unsigned char ch = (unsigned char)*p;
            if (ch == '"')       out("\\\"");
            else if (ch == '\\') out("\\\\");
            else if (ch == '\n') out("\\n");
            else if (ch == '\t') out("\\t");
            else if (ch == '\r') out("\\r");
            else if (ch < 0x20 || ch >= 0x7f)
                outf("\\x%02x", (unsigned)ch);
            else
                std::fputc(ch, out_);
        }
        out("\";\n");
    }
    out("\n");
}

// ── emit_forward_decls — declara todas las funciones antes que sus cuerpos ────────────
void CodegenC::emit_forward_decls(StmtList* defs) noexcept {
    out("/* --- Forward declarations --- */\n");
    for (StmtList* sl = defs; sl; sl = sl->next) {
        Node* n = sl->stmt;
        if (!n || n->kind != NK::FuncDef) continue;
        const char* cname = c_name(n->func_def.name);
        if (std::strcmp(n->func_def.name, "main") == 0) has_main_ = true;
        outf("bword_t %s(bword_t __b_nargs", cname);
        int i = 0;
        for (ParamList* p = n->func_def.params; p; p = p->next, ++i) {
            outf(", bword_t %s", p->name);
        }
        out(");\n");
    }
    out("\n");
}

// ── is_runtime_name de ejecución ───────────────────────────── ──────────────────────────────
static bool is_runtime_name(const char* name) noexcept {
    static const char* const kRuntimeNames[] = {
        "char", "close", "concat", "exit", "flush", "getchar", "getstr",
        "getvec", "lchar", "length", "openr", "openw", "printf", "putchar",
        "putstr", "read", "rlsevec", "write", "nargs",
    };
    for (const char* rn : kRuntimeNames)
        if (std::strcmp(name, rn) == 0) return true;
    return false;
}

// ── emit_global ─────────────────────────────── ────────────────────────────────
void CodegenC::emit_global(Node* n) noexcept {
    if (n->kind == NK::ExtrnDecl) {
        for (int i = 0; i < n->extrn_decl.count; ++i) {
            const char* nm = n->extrn_decl.names[i];
            if (is_runtime_name(nm)) continue;
            if (is_call_target(nm)) {
                outf("bword_t %s();\n", c_name(nm));
            } else {
                outf("extern bword_t %s;\n", c_name(nm));
            }
        }
        out("/* extrn:");
        for (int i = 0; i < n->extrn_decl.count; ++i) {
            out(" "); out(n->extrn_decl.names[i]);
            if (i < n->extrn_decl.count - 1) out(",");
        }
        out(" */\n");
        return;
    }
    if (n->kind == NK::GlobalVar) {
        IvalList* iv = n->global_var.ivals;
        outf("bword_t %s = ", c_name(n->global_var.name));
        if (!iv) {
            out("0");
        } else if (iv->is_name) {
            outf("(bword_t)&%s", c_name(iv->name));
        } else {
            outf("%lld", (long long)iv->val);
        }
        out(";\n");
    } else if (n->kind == NK::GlobalVec) {
        int sz = n->global_vec.size;
        if (sz < 0) {
            sz = 0;
            for (IvalList* iv = n->global_vec.ivals; iv; iv = iv->next) ++sz;
        }
        const char* cname = c_name(n->global_vec.name);
        // El +1 es la convención original de B.
        outf("bword_t %s_data_[%d]", cname, sz + 1);
        // Emitir inicializadores si están presentes
        IvalList* iv = n->global_vec.ivals;
        if (iv) {
            out(" = {");
            bool first = true;
            for (; iv; iv = iv->next) {
                if (!first) out(", ");
                first = false;
                if (iv->is_name) outf("(bword_t)&%s", c_name(iv->name));
                else             outf("%lld", (long long)iv->val);
            }
            out("}");
        }
        outf(";\nbword_t %s = (bword_t)%s_data_;\n", cname, cname);
    }
}

// ── emit_func ──────────────────────────────── ─────────────────────────────────
void CodegenC::emit_func(Node* n) noexcept {
    clear_locals();
    // Registrar parámetros como locales (sin prefijo b_)
    for (ParamList* p = n->func_def.params; p; p = p->next)
        reg_local(p->name);
    struct AutoScanner {
        CodegenC* cg;
        void scan(Node* stmt) noexcept {
            if (!stmt) return;
            switch (stmt->kind) {
                case NK::AutoDecl:
                    for (AutoItem* it = stmt->auto_decl.items; it; it = it->next)
                        cg->reg_local(it->name);
                    break;
                case NK::Block:
                    for (StmtList* sl = stmt->block.stmts; sl; sl = sl->next)
                        scan(sl->stmt);
                    break;
                case NK::IfStmt:
                    scan(stmt->if_stmt.then_);
                    scan(stmt->if_stmt.else_);
                    break;
                case NK::WhileStmt:
                    scan(stmt->while_stmt.body);
                    break;
                case NK::ForStmt:
                    scan(stmt->for_stmt.body);
                    break;
                case NK::SwitchStmt:
                    scan(stmt->switch_stmt.body);
                    break;
                case NK::CaseStmt:
                    scan(stmt->case_stmt.stmt);
                    break;
                case NK::DefaultStmt:
                    scan(stmt->default_stmt.stmt);
                    break;
                case NK::Label:
                    scan(stmt->label.stmt);
                    break;
                default:
                    break;
            }
        }
    };
    AutoScanner{this}.scan(n->func_def.body);

    outf("bword_t %s(bword_t __b_nargs", c_name(n->func_def.name));
    int i = 0;
    for (ParamList* p = n->func_def.params; p; p = p->next, ++i) {
        outf(", bword_t %s", p->name); // parámetros: sin prefijo
    }
    out(")\n");
    emit_stmt(n->func_def.body, 0);
}

// ── emit_stmt ──────────────────────────────── ─────────────────────────────────
void CodegenC::emit_stmt(Node* n, int ind) noexcept {
    if (!n) { indent(ind); out(";\n"); return; }
    switch (n->kind) {
        case NK::Block:
            emit_block(n, ind);
            break;

        case NK::AutoDecl:
            emit_auto_decl(n, ind);
            break;

        case NK::ExtrnDecl:
            indent(ind);
            out("/* extrn:");
            for (int i = 0; i < n->extrn_decl.count; ++i) {
                out(" "); out(n->extrn_decl.names[i]);
                if (i < n->extrn_decl.count - 1) out(",");
            }
            out(" */\n");
            break;

        case NK::ExprStmt:
            indent(ind);
            if (n->expr_stmt.expr) {
                emit_expr(n->expr_stmt.expr, 0);
            }
            out(";\n");
            break;

        case NK::IfStmt:
            indent(ind); out("if (");
            emit_expr(n->if_stmt.cond, 0);
            out(") ");
            if (n->if_stmt.then_->kind == NK::Block)
                emit_stmt(n->if_stmt.then_, ind);
            else {
                out("\n");
                emit_stmt(n->if_stmt.then_, ind + 1);
            }
            if (n->if_stmt.else_) {
                indent(ind); out("else ");
                if (n->if_stmt.else_->kind == NK::Block ||
                    n->if_stmt.else_->kind == NK::IfStmt)
                    emit_stmt(n->if_stmt.else_, ind);
                else {
                    out("\n");
                    emit_stmt(n->if_stmt.else_, ind + 1);
                }
            }
            break;

        case NK::WhileStmt:
            indent(ind); out("while (");
            emit_expr(n->while_stmt.cond, 0);
            out(") ");
            if (n->while_stmt.body->kind == NK::Block)
                emit_stmt(n->while_stmt.body, ind);
            else {
                out("\n");
                emit_stmt(n->while_stmt.body, ind + 1);
            }
            break;

        case NK::ForStmt:
            indent(ind); out("for (");
            if (n->for_stmt.init) emit_expr(n->for_stmt.init, 0);
            out("; ");
            if (n->for_stmt.cond) emit_expr(n->for_stmt.cond, 0);
            out("; ");
            if (n->for_stmt.step) emit_expr(n->for_stmt.step, 0);
            out(") ");
            if (n->for_stmt.body->kind == NK::Block)
                emit_stmt(n->for_stmt.body, ind);
            else {
                out("\n");
                emit_stmt(n->for_stmt.body, ind + 1);
            }
            break;

        case NK::SwitchStmt:
            indent(ind); out("switch ((int)(");
            emit_expr(n->switch_stmt.expr, 0);
            out(")) ");
            emit_stmt(n->switch_stmt.body, ind);
            break;

        case NK::CaseStmt:
            indent(ind);
            outf("case %lld: ", (long long)n->case_stmt.val);
            emit_stmt(n->case_stmt.stmt, ind);
            // El interruptor B no tiene interrupción implícita
            break;

        case NK::DefaultStmt:
            indent(ind); out("default: ");
            emit_stmt(n->default_stmt.stmt, ind);
            break;

        case NK::GotoStmt:
            indent(ind);
            if (n->goto_stmt.name) {
                // GOTO simple: ir a nombre de etiqueta;
                outf("goto b_lbl_%s;\n", n->goto_stmt.name);
            } else {
                // GOTO computado: ir a *expr;  (Extensión GCC/Clang __builtin_goto)
                out("goto *((void*)(");
                emit_expr(n->goto_stmt.expr, 0);
                out("));\n");
            }
            break;

        case NK::Label:
            // Las etiquetas no reciben sangría (convención C)
            outf("b_lbl_%s: ", n->label.name);
            emit_stmt(n->label.stmt, ind);
            break;

        case NK::ReturnStmt:
            indent(ind); out("return");
            if (n->return_stmt.expr) {
                out(" (bword_t)("); emit_expr(n->return_stmt.expr, 0); out(")");
            } else {
                out(" 0");
            }
            out(";\n");
            break;

        case NK::BreakStmt:
            indent(ind); out("break;\n");
            break;

        default:
            Diag::ice("emit_stmt: unexpected node kind");
            break;
    }
}

// ── emit_block ──────────────────────────────── ────────────────────────────────
void CodegenC::emit_block(Node* n, int ind) noexcept {
    indent(ind); out("{\n");
    for (StmtList* sl = n->block.stmts; sl; sl = sl->next)
        emit_stmt(sl->stmt, ind + 1);
    indent(ind); out("}\n");
}

// ── emit_auto_decl ────────────────────────────── ──────────────────────────────
void CodegenC::emit_auto_decl(Node* n, int ind) noexcept {
    // auto decl: emite variables sin el prefijo b_ (son locales)
    for (AutoItem* item = n->auto_decl.items; item; item = item->next) {
        if (item->vec_size >= 0) {
            int sz = item->vec_size == 0 ? 1 : item->vec_size;
            indent(ind);
            outf("bword_t %s__vec_[%d];\n", item->name, sz + 1);
            indent(ind);
            outf("bword_t %s = (bword_t)%s__vec_;\n", item->name, item->name);
        } else {
            indent(ind);
            outf("bword_t %s = %lld;\n", item->name, (long long)item->ival);
        }
    }
}

// ── expr_prec — precedencia del paréntesis ───────────────────────────────
int CodegenC::expr_prec(Node* n) noexcept {
    if (!n) return 99;
    switch (n->kind) {
        case NK::Assign:  return 1;
        case NK::Ternary: return 2;
        case NK::Binary: {
            switch (n->binary.op) {
                case TK::PipePipe:  return 3;
                case TK::AmpAmp:    return 4;
                case TK::Pipe:      return 5;
                case TK::Caret:     return 6;
                case TK::Amp:       return 7;
                case TK::EqEq:
                case TK::BangEq:    return 8;
                case TK::Lt: case TK::Gt:
                case TK::LtEq: case TK::GtEq: return 9;
                case TK::LtLt:
                case TK::GtGt:      return 10;
                case TK::Plus:
                case TK::Minus:     return 11;
                case TK::Star:
                case TK::Slash:
                case TK::Percent:   return 12;
                default:            return 13;
            }
        }
        case NK::Negate: case NK::Not: case NK::Compl:
        case NK::Deref:  case NK::AddrOf:
        case NK::PreInc: case NK::PreDec: return 14;
        case NK::PostInc: case NK::PostDec:
        case NK::Index: case NK::Call:     return 15;
        default:                           return 16;
    }
}

// ── emit_expr ──────────────────────────────── ─────────────────────────────────
void CodegenC::emit_expr(Node* n, int outer_prec) noexcept {
    if (!n) return;
    int my_prec = expr_prec(n);
    bool need_paren = my_prec < outer_prec;
    if (need_paren) out("(");

    switch (n->kind) {
        case NK::IntLit:
            outf("%lld", (long long)n->ival);
            break;
        case NK::CharLit:
            // Emitir como número entero (bword_t)
            outf("%lld", (long long)n->ival);
            break;
        case NK::StrLit:
            outf("(bword_t)b_str_%u", n->str.str_idx);
            break;
        case NK::Ident:
            // Vars/params locales: emitir tal cual. Globales/funciones: use c_name.
            if (is_local(n->ident.name))
                out(n->ident.name);
            else
                out(c_name(n->ident.name));
            break;
        case NK::Binary:
            emit_binary(n, my_prec);
            break;
        case NK::Assign:
            emit_assign(n, my_prec);
            break;
        case NK::Ternary:
            emit_expr(n->ternary.cond,  my_prec + 1);
            out(" ? ");
            emit_expr(n->ternary.then_, my_prec);
            out(" : ");
            emit_expr(n->ternary.else_, my_prec);
            break;
        case NK::Call:
            emit_call(n);
            break;
        case NK::Index:
            out("*(bword_t*)(");
            emit_expr(n->index.base, 0);
            out(" + sizeof(bword_t)*(");
            emit_expr(n->index.idx, 0);
            out("))");
            break;
        case NK::Negate:
            out("-("); emit_expr(n->unary.operand, my_prec); out(")");
            break;
        case NK::Not:
            out("!("); emit_expr(n->unary.operand, my_prec); out(")");
            break;
        case NK::Compl:
            out("~("); emit_expr(n->unary.operand, my_prec); out(")");
            break;
        case NK::Deref:
            out("*(bword_t*)(");
            emit_expr(n->unary.operand, 0);
            out(")");
            break;
        case NK::AddrOf:
            out("(bword_t)&(");
            emit_expr(n->unary.operand, 0);
            out(")");
            break;
        case NK::PreInc:
            out("++("); emit_expr(n->unary.operand, 0); out(")");
            break;
        case NK::PreDec:
            out("--("); emit_expr(n->unary.operand, 0); out(")");
            break;
        case NK::PostInc:
            out("("); emit_expr(n->unary.operand, 0); out(")++");
            break;
        case NK::PostDec:
            out("("); emit_expr(n->unary.operand, 0); out(")--");
            break;
        default:
            Diag::ice("emit_expr: unexpected node kind");
            break;
    }

    if (need_paren) out(")");
}

// ── emit_binary ─────────────────────────────── ────────────────────────────────
void CodegenC::emit_binary(Node* n, int prec) noexcept {
    const char* op;
    switch (n->binary.op) {
        case TK::Plus:     op = "+";   break;
        case TK::Minus:    op = "-";   break;
        case TK::Star:     op = "*";   break;
        case TK::Slash:    op = "/";   break;
        case TK::Percent:  op = "%";   break;
        case TK::Amp:      op = "&";   break;
        case TK::Pipe:     op = "|";   break;
        case TK::Caret:    op = "^";   break;
        case TK::LtLt:     op = "<<";  break;
        case TK::GtGt:     op = ">>";  break;
        case TK::Lt:       op = "<";   break;
        case TK::Gt:       op = ">";   break;
        case TK::LtEq:     op = "<=";  break;
        case TK::GtEq:     op = ">=";  break;
        case TK::EqEq:     op = "==";  break;
        case TK::BangEq:   op = "!=";  break;
        case TK::AmpAmp:   op = "&&";  break;
        case TK::PipePipe: op = "||";  break;
        default:           op = "??";  break;
    }
    emit_expr(n->binary.lhs, prec);
    outf(" %s ", op);
    emit_expr(n->binary.rhs, prec + 1);
}

// ── emit_assign ─────────────────────────────── ────────────────────────────────
void CodegenC::emit_assign(Node* n, int prec) noexcept {
    // Para el índice izquierdo: *(bword_t*)(base + tamaño*idx) = derecho
    if (n->binary.lhs && n->binary.lhs->kind == NK::Index) {
        Node* idx_node = n->binary.lhs;
        out("(*(bword_t*)(");
        emit_expr(idx_node->index.base, 0);
        out(" + sizeof(bword_t)*(");
        emit_expr(idx_node->index.idx, 0);
        out(")))");
        outf(" %s ", assign_op_str(n->binary.op));
        emit_expr(n->binary.rhs, prec);
    } else if (n->binary.lhs && n->binary.lhs->kind == NK::Deref) {
        out("(*(bword_t*)(");
        emit_expr(n->binary.lhs->unary.operand, 0);
        out("))");
        outf(" %s ", assign_op_str(n->binary.op));
        emit_expr(n->binary.rhs, prec);
    } else {
        emit_expr(n->binary.lhs, prec + 1);
        outf(" %s ", assign_op_str(n->binary.op));
        emit_expr(n->binary.rhs, prec);
    }
}

// ── emit_call ─────────────────────────────── ─────────────────────────────────
static bool is_variadic_rt(const char* name) noexcept {
    // Sólo b_printf es verdaderamente variado en tiempo de ejecución.
    // Todas las demás funciones b_* tienen aridad fija.
    return (name[0]=='b' && name[1]=='_' &&
            (std::strcmp(name+2, "printf") == 0 ||
             std::strcmp(name+2, "sprintf") == 0));
}

void CodegenC::emit_call(Node* n) noexcept {
    // Interceptar nargos()
    if (n->call.func && n->call.func->kind == NK::Ident &&
        std::strcmp(n->call.func->ident.name, "nargs") == 0) {
        out("__b_nargs");
        return;
    }

    // Determine si el destinatario es una función de tiempo de ejecución variable conocida.
    bool variadic = false;
    if (n->call.func && n->call.func->kind == NK::Ident) {
        variadic = is_variadic_rt(c_name(n->call.func->ident.name));
    }

    if (variadic) {
        // Conversión a puntero de función variable: (bword_t(*)(bword_t, ...))
        out("((bword_t(*)(bword_t, ...))");
    } else {
        // Reparto de aridad fija: (bword_t(*)(bword_t, bword_t, ..., bword_t))
        out("((bword_t(*)(");
        out("bword_t"); // __b_nargs
        for (int i = 0; i < n->call.n_args; ++i)
            out(", bword_t");
        out("))");
    }

    if (n->call.func && n->call.func->kind == NK::Ident) {
        out(c_name(n->call.func->ident.name));
    } else {
        out("(");
        emit_expr(n->call.func, 0);
        out(")");
    }
    out(")");

    out("(");
    outf("%d", n->call.n_args); // __b_nargs: recuento de argumentos real
    for (ArgList* a = n->call.args; a; a = a->next) {
        out(", (bword_t)("); emit_expr(a->expr, 0); out(")");
    }
    out(")");
}
