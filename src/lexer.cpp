// bcomp/lexer.cpp: implementación de Lexer en lenguaje B.

#include "bcomp/lexer.hpp"
#include <cctype>
#include <cstdio>
#include <cstring>

// ── inicio ────────────────────────────────── ───────────────────────────────────
void Lexer::init(std::string_view src, Arena *arena) noexcept {
  src_begin_ = src.data();
  pos_ = src.data();
  end_ = src.data() + src.size();
  arena_ = arena;
  line_ = 1;
  col_ = 1;
  str_count_ = 0;
  cur_ = next(); // preparar la anticipación
}

// ── advance / eat / expect ────────────────────────────────────────────────────
Token Lexer::advance() noexcept {
  Token t = cur_;
  cur_ = next();
  return t;
}

bool Lexer::eat(TK kind) noexcept {
  if (cur_.kind == kind) {
    advance();
    return true;
  }
  return false;
}

bool Lexer::expect(TK kind) noexcept {
  if (eat(kind))
    return true;

  if (cur_.kind == TK::Error) {
    return false;
  }

  char got_buf[80];
  const char* got_desc;
  switch (cur_.kind) {
    case TK::Ident:
    case TK::IntLit:
    case TK::StrLit:
    case TK::CharLit: {
      int n = (int)cur_.lexeme.size();
      if (n > 40) n = 40; // evitar overflow de got_buf con lexemas larguisimos
      std::snprintf(got_buf, sizeof(got_buf), "'%.*s'", n, cur_.lexeme.data());
      got_desc = got_buf;
      break;
    }
    case TK::Eof:
      got_desc = "end of file";
      break;
    default:
      got_desc = tk_name(cur_.kind);
      break;
  }

  char buf[160];
  std::snprintf(buf, sizeof(buf), "expected %s, found %s", tk_name(kind), got_desc);

  uint32_t len = (uint32_t)cur_.lexeme.size();
  if (len == 0) len = 1; // EOF u otros tokens sin texto: subrayar 1 columna
  Diag::error(cur_.line, cur_.col, len, buf);
  return false;
}

// ── consume_c — avanzar un carácter ──────────────────── ────────────────────
char Lexer::consume_c() noexcept {
  char c = *pos_++;
  if (c == '\n') {
    ++line_;
    col_ = 1;
  } else {
    ++col_;
  }
  return c;
}

// ── B secuencias de escape ──────────────────── ─────────────────────
char Lexer::b_escape(char c) noexcept {
  switch (c) {
  case 'n':
    return '\n';
  case 't':
    return '\t';
  case '0':
    return '\0';
  case '*':
    return '*';
  case '\'':
    return '\'';
  case '"':
    return '"';
  case 'e':
    return '\x04'; // EOT
  case '(':
    return '\n'; // nueva línea alternativa (herencia BCPL)
  case ')':
    return '\n';
  default:
    return c;
  }
}

// ── omitir espacios en blanco y /* ... */ comentarios ────────────────────────────────────
void Lexer::skip_whitespace_and_comments() noexcept {
  while (pos_ < end_) {
    char c = *pos_;
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f') {
      consume_c();
    } else if (c == '/' && pos_ + 1 < end_ && *(pos_ + 1) == '*') {
      // Bloquear comentario /* ... */
      pos_ += 2;
      col_ += 2;
      while (pos_ + 1 < end_) {
        if (*pos_ == '*' && *(pos_ + 1) == '/') {
          pos_ += 2;
          col_ += 2;
          break;
        }
        consume_c();
      }
    } else {
      break;
    }
  }
}

// ── Búsqueda de palabras clave ───────
TK Lexer::kw_lookup(std::string_view s) noexcept {
  // Ordenado por frecuencia para ganancias de salida temprana
  switch (s.size()) {
  case 2:
    if (s == "if")
      return TK::KwIf;
    break;
  case 3:
    if (s == "for")
      return TK::KwFor;
    break;
  case 4:
    if (s == "auto")
      return TK::KwAuto;
    if (s == "else")
      return TK::KwElse;
    if (s == "goto")
      return TK::KwGoto;
    if (s == "case")
      return TK::KwCase;
    break;
  case 5:
    if (s == "while")
      return TK::KwWhile;
    if (s == "extrn")
      return TK::KwExtrn;
    if (s == "break")
      return TK::KwBreak;
    break;
  case 6:
    if (s == "return")
      return TK::KwReturn;
    if (s == "switch")
      return TK::KwSwitch;
    break;
  case 7:
    if (s == "default")
      return TK::KwDefault;
    break;
  default:
    break;
  }
  return TK::Ident;
}

// ── lex_ident_or_kw ───────────────────────────────────────────────────────────
Token Lexer::lex_ident_or_kw() noexcept {
  Token t;
  t.line = line_;
  t.col = col_;
  const char *start = pos_;
  while (pos_ < end_ && (std::isalnum((unsigned char)*pos_) || *pos_ == '_'))
    ++pos_, ++col_;
  t.lexeme = {start, static_cast<std::size_t>(pos_ - start)};
  t.kind = kw_lookup(t.lexeme);
  return t;
}

// ── lex_number — decimal u octal ─────────────────────────────
Token Lexer::lex_number() noexcept {
  Token t;
  t.line = line_;
  t.col = col_;
  const char *start = pos_;
  ubword_t val = 0;
  bool octal = (*pos_ == '0' && pos_ + 1 < end_ &&
                std::isdigit((unsigned char)*(pos_ + 1)));
  if (octal) {
    ++pos_;
    ++col_; // omitir el inicio 0
    while (pos_ < end_ && *pos_ >= '0' && *pos_ <= '7') {
      val = val * 8 + static_cast<ubword_t>(*pos_ - '0');
      ++pos_;
      ++col_;
    }
  } else {
    while (pos_ < end_ && std::isdigit((unsigned char)*pos_)) {
      val = val * 10 + static_cast<ubword_t>(*pos_ - '0');
      ++pos_;
      ++col_;
    }
  }
  t.lexeme = {start, static_cast<std::size_t>(pos_ - start)};
  t.kind = TK::IntLit;
  t.ival = static_cast<bword_t>(val);
  return t;
}

// ── lex_char_lit — 'x' o '*n' o 'abc' (multicarácter -> palabra empaquetada) ───────────
Token Lexer::lex_char_lit() noexcept {
  Token t;
  t.line = line_;
  t.col = col_;
  const char *start = pos_;
  ++pos_;
  ++col_; // consumir apertura'

  ubword_t val = 0;
  int shift = 0;
  while (pos_ < end_ && *pos_ != '\'') {
    char c;
    if (*pos_ == '*' && pos_ + 1 < end_) {
      ++pos_;
      ++col_;
      c = b_escape(*pos_);
    } else {
      c = *pos_;
    }
    ++pos_;
    ++col_;
    if (shift < (int)(kWordSize * 8))
      val |= (static_cast<ubword_t>((unsigned char)c) << shift);
    shift += 8;
  }
  if (pos_ < end_) {
    ++pos_;
    ++col_;
  } // consumir cerrando'

  t.lexeme = {start, static_cast<std::size_t>(pos_ - start)};
  t.kind = TK::CharLit;
  t.ival = static_cast<bword_t>(val);
  return t;
}

// ── lex_string_lit — "..." con secuencias de escape B ───────────────────────────
Token Lexer::lex_string_lit() noexcept {
  Token t;
  t.line = line_;
  t.col = col_;
  const char *start = pos_;
  ++pos_;
  ++col_; // consumir apertura "

  // Construye la cadena decodificada en la arena (búfer temporal)
  char tmp[4096];
  int len = 0;
  while (pos_ < end_ && *pos_ != '"') {
    char c;
    if (*pos_ == '*' && pos_ + 1 < end_) {
      ++pos_;
      ++col_;
      c = b_escape(*pos_);
    } else {
      c = *pos_;
    }
    ++pos_;
    ++col_;
    if (len < (int)sizeof(tmp) - 1)
      tmp[len++] = c;
  }
  if (pos_ < end_) {
    ++pos_;
    ++col_;
  } // consumir cierre "
  tmp[len] = '\0';

  t.lexeme = {start, static_cast<std::size_t>(pos_ - start)};
  t.kind = TK::StrLit;
  t.ival =
      static_cast<bword_t>(intern_string({tmp, static_cast<std::size_t>(len)}));
  return t;
}

// ── lex_eq_compound ─────────────
Token Lexer::lex_eq_compound() noexcept {
  Token t;
  t.line = line_;
  t.col = col_;
  const char *start = pos_;
  ++pos_;
  ++col_; // consumir '='

  if (pos_ >= end_) {
    t.lexeme = {start, 1};
    t.kind = TK::Eq;
    return t;
  }

  TK kind = TK::Eq;
  switch (*pos_) {
  case '=':
    ++pos_;
    ++col_;
    kind = TK::EqEq;
    break;
  case '+':
    ++pos_;
    ++col_;
    kind = TK::EqPlus;
    break;
  case '-':
    ++pos_;
    ++col_;
    kind = TK::EqMinus;
    break;
  case '*':
    ++pos_;
    ++col_;
    kind = TK::EqStar;
    break;
  case '/':
    ++pos_;
    ++col_;
    kind = TK::EqSlash;
    break;
  case '%':
    ++pos_;
    ++col_;
    kind = TK::EqPercent;
    break;
  case '&':
    ++pos_;
    ++col_;
    kind = TK::EqAmp;
    break;
  case '|':
    ++pos_;
    ++col_;
    kind = TK::EqPipe;
    break;
  case '^':
    ++pos_;
    ++col_;
    kind = TK::EqCaret;
    break;
  case '<': // =<<
    if (pos_ + 1 < end_ && *(pos_ + 1) == '<') {
      pos_ += 2;
      col_ += 2;
      kind = TK::EqLtLt;
    }
    break;
  case '>': // =>>
    if (pos_ + 1 < end_ && *(pos_ + 1) == '>') {
      pos_ += 2;
      col_ += 2;
      kind = TK::EqGtGt;
    }
    break;
  default:
    break; // simple '='
  }
  t.kind = kind;
  t.lexeme = {start, static_cast<std::size_t>(pos_ - start)};
  return t;
}

// ── intern_string — almacena la cadena B decodificada en la arena ──────────────────────────
uint32_t Lexer::intern_string(std::string_view s) noexcept {
  if (str_count_ >= kMaxStringLits) {
    Diag::fatal("too many string literals");
  }
  uint32_t idx = str_count_++;
  char *buf = arena_->alloc_bytes(s.size() + 1);
  std::memcpy(buf, s.data(), s.size());
  buf[s.size()] = '\0';
  str_table_[idx] = buf;
  return idx;
}

// ── next — función principal de tokenización ──────────────────── ────────────────────
Token Lexer::next() noexcept {
  skip_whitespace_and_comments();

  if (pos_ >= end_) {
    Token t;
    t.kind = TK::Eof;
    t.line = line_;
    t.col = col_;
    t.lexeme = {"", 0};
    return t;
  }

  char c = *pos_;

  // Identificador/palabra clave
  if (std::isalpha((unsigned char)c) || c == '_')
    return lex_ident_or_kw();

  // número literal
  if (std::isdigit((unsigned char)c))
    return lex_number();

  // Literal de caracteres
  if (c == '\'')
    return lex_char_lit();

  // Literal de cadena
  if (c == '"')
    return lex_string_lit();

  // Todos los demás: cree el token con un solo carácter (predeterminado) y luego verifique el carácter múltiple
  Token t;
  t.line = line_;
  t.col = col_;
  const char *start = pos_;

  auto simple = [&](TK k, int len = 1) {
    pos_ += len;
    col_ += (uint32_t)len;
    t.kind = k;
    t.lexeme = {start, (std::size_t)len};
  };

  switch (c) {
  case '(':
    simple(TK::LParen);
    break;
  case ')':
    simple(TK::RParen);
    break;
  case '{':
    simple(TK::LBrace);
    break;
  case '}':
    simple(TK::RBrace);
    break;
  case '[':
    simple(TK::LBrack);
    break;
  case ']':
    simple(TK::RBrack);
    break;
  case ';':
    simple(TK::Semi);
    break;
  case ',':
    simple(TK::Comma);
    break;
  case ':':
    simple(TK::Colon);
    break;
  case '?':
    simple(TK::Question);
    break;
  case '~':
    simple(TK::Tilde);
    break;
  case '^':
    simple(TK::Caret);
    break;

  case '=':
    return lex_eq_compound();

  case '+':
    if (pos_ + 1 < end_ && *(pos_ + 1) == '+')
      simple(TK::PlusPlus, 2);
    else
      simple(TK::Plus);
    break;
  case '-':
    if (pos_ + 1 < end_ && *(pos_ + 1) == '-')
      simple(TK::MinusMinus, 2);
    else
      simple(TK::Minus);
    break;
  case '*':
    simple(TK::Star);
    break;
  case '/':
    simple(TK::Slash);
    break;
  case '%':
    simple(TK::Percent);
    break;

  case '&':
    if (pos_ + 1 < end_ && *(pos_ + 1) == '&')
      simple(TK::AmpAmp, 2);
    else
      simple(TK::Amp);
    break;
  case '|':
    if (pos_ + 1 < end_ && *(pos_ + 1) == '|')
      simple(TK::PipePipe, 2);
    else
      simple(TK::Pipe);
    break;
  case '!':
    if (pos_ + 1 < end_ && *(pos_ + 1) == '=')
      simple(TK::BangEq, 2);
    else
      simple(TK::Bang);
    break;
  case '<':
    if (pos_ + 1 < end_ && *(pos_ + 1) == '<')
      simple(TK::LtLt, 2);
    else if (pos_ + 1 < end_ && *(pos_ + 1) == '=')
      simple(TK::LtEq, 2);
    else
      simple(TK::Lt);
    break;
  case '>':
    if (pos_ + 1 < end_ && *(pos_ + 1) == '>')
      simple(TK::GtGt, 2);
    else if (pos_ + 1 < end_ && *(pos_ + 1) == '=')
      simple(TK::GtEq, 2);
    else
      simple(TK::Gt);
    break;

  default: {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "unexpected character '%c' (0x%02x)",
                  (std::isprint((unsigned char)c) ? c : '?'), (unsigned char)c);
    Diag::error(line_, col_, 1, buf);
    simple(TK::Error);
    break;
  }
  }
  return t;
}