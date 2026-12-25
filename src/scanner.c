#include "tree_sitter/alloc.h"
#include "tree_sitter/array.h"
#include "tree_sitter/parser.h"
#include <stdio.h>

// #define DJOT_SCANNER_DEBUG

#ifdef DJOT_SCANNER_DEBUG
#include <assert.h>
#endif

// The different tokens the external scanner support
// See `externals` in `grammar.js` for a description of most of them.
typedef enum {
  IGNORED,

  BLOCK_CLOSE,
  EOF_OR_NEWLINE,
  NEWLINE,
  NEWLINE_INLINE,
  NON_WHITESPACE_CHECK,
  HARD_LINE_BREAK,

  HEADING_BEGIN,
  HEADING_CONTINUATION,
  DIV_OPENER_CHECK,
  DIV_BEGIN,
  DIV_END,
  CODE_BLOCK_BEGIN,
  CODE_BLOCK_END,
  LIST_MARKER_DASH,
  LIST_MARKER_STAR,
  LIST_MARKER_PLUS,
  LIST_MARKER_TASK_BEGIN,
  LIST_MARKER_DEFINITION,
  LIST_MARKER_DECIMAL_PERIOD,
  LIST_MARKER_LOWER_ALPHA_PERIOD,
  LIST_MARKER_UPPER_ALPHA_PERIOD,
  LIST_MARKER_LOWER_ROMAN_PERIOD,
  LIST_MARKER_UPPER_ROMAN_PERIOD,
  LIST_MARKER_DECIMAL_PAREN,
  LIST_MARKER_LOWER_ALPHA_PAREN,
  LIST_MARKER_UPPER_ALPHA_PAREN,
  LIST_MARKER_LOWER_ROMAN_PAREN,
  LIST_MARKER_UPPER_ROMAN_PAREN,
  LIST_MARKER_DECIMAL_PARENS,
  LIST_MARKER_LOWER_ALPHA_PARENS,
  LIST_MARKER_UPPER_ALPHA_PARENS,
  LIST_MARKER_LOWER_ROMAN_PARENS,
  LIST_MARKER_UPPER_ROMAN_PARENS,
  LIST_ITEM_CONTINUATION,
  LIST_ITEM_END,
  INDENTED_CONTENT_SPACER,
  CLOSE_PARAGRAPH,
  BLOCK_QUOTE_BEGIN,
  BLOCK_QUOTE_CONTINUATION,
  THEMATIC_BREAK_DASH,
  THEMATIC_BREAK_STAR,
  FOOTNOTE_MARK_BEGIN,
  FOOTNOTE_CONTINUATION,
  FOOTNOTE_END,
  LINK_REF_DEF_MARK_BEGIN,
  LINK_REF_DEF_LABEL_END,
  TABLE_HEADER_BEGIN,
  TABLE_SEPARATOR_BEGIN,
  TABLE_ROW_BEGIN,
  TABLE_ROW_END_NEWLINE,
  TABLE_CONTINUES,
  TABLE_CELL_END,
  TABLE_CAPTION_BEGIN,
  TABLE_CAPTION_END,
  BLOCK_ATTRIBUTE_BEGIN,
  COMMENT_END_MARKER,
  COMMENT_CLOSE,
  COMMENT_NEWLINE,
  BLOCK_ATTRIBUTE_END,
  BLOCK_ATTRIBUTE_QUOTE_CONTINUATION,

  INLINE_COMMENT_BEGIN,

  VERBATIM_BEGIN,
  VERBATIM_END,
  VERBATIM_CONTENT,

  // The different spans.
  // Begin is marked by a zero-width token to push elements on the open stack
  // (unless when we're parsing a fallback token).
  // End scans an actual ending token (such as `_}` or `_`) and checks the open
  // stack.
  EMPHASIS_MARK_BEGIN,
  EMPHASIS_END,
  STRONG_MARK_BEGIN,
  STRONG_END,
  SUPERSCRIPT_MARK_BEGIN,
  SUPERSCRIPT_END,
  SUBSCRIPT_MARK_BEGIN,
  SUBSCRIPT_END,
  HIGHLIGHTED_MARK_BEGIN,
  HIGHLIGHTED_END,
  INSERT_MARK_BEGIN,
  INSERT_END,
  DELETE_MARK_BEGIN,
  DELETE_END,

  PARENS_SPAN_MARK_BEGIN,
  PARENS_SPAN_END,
  CURLY_BRACKET_SPAN_MARK_BEGIN,
  CURLY_BRACKET_SPAN_END,
  SQUARE_BRACKET_SPAN_MARK_BEGIN,
  SQUARE_BRACKET_SPAN_END,
  IMAGE_OPEN_CHECK,
  BRACKETED_TEXT_OPEN_CHECK,
  SQUARE_BRACKET_SPAN_TEXT_CLOSE,
  AUTOLINK_BEGIN,

  IN_FALLBACK,

  ERROR,
} TokenType;

// The different blocks in Djot that we track,
// in order to match or close them properly.
// Note that paragraphs are anonymous and aren't tracked.
typedef enum {
  BLOCK_QUOTE,
  CODE_BLOCK,
  DIV,
  SECTION,
  HEADING,
  FOOTNOTE,
  LINK_REF_DEF,
  TABLE_ROW,
  TABLE_CAPTION,
  LIST_DASH,
  LIST_STAR,
  LIST_PLUS,
  LIST_TASK,
  LIST_DEFINITION,
  LIST_DECIMAL_PERIOD,
  LIST_LOWER_ALPHA_PERIOD,
  LIST_UPPER_ALPHA_PERIOD,
  LIST_LOWER_ROMAN_PERIOD,
  LIST_UPPER_ROMAN_PERIOD,
  LIST_DECIMAL_PAREN,
  LIST_LOWER_ALPHA_PAREN,
  LIST_UPPER_ALPHA_PAREN,
  LIST_LOWER_ROMAN_PAREN,
  LIST_UPPER_ROMAN_PAREN,
  LIST_DECIMAL_PARENS,
  LIST_LOWER_ALPHA_PARENS,
  LIST_UPPER_ALPHA_PARENS,
  LIST_LOWER_ROMAN_PARENS,
  LIST_UPPER_ROMAN_PARENS,
} BlockType;

// The different types of "numbers" in ordered lists.
typedef enum {
  DECIMAL,
  LOWER_ALPHA,
  UPPER_ALPHA,
  LOWER_ROMAN,
  UPPER_ROMAN,
} OrderedListType;

typedef struct {
  BlockType type;
  // Data depends on the block type.
  // Can be indentation, number of opening/ending symbols, or number of cells in
  // a table row.
  uint8_t data;
} Block;

typedef enum {
  VERBATIM,
  EMPHASIS,
  EMPHASIS_BRACKETED,
  STRONG,
  STRONG_BRACKETED,
  SUPERSCRIPT,
  SUBSCRIPT,
  HIGHLIGHTED,
  INSERT,
  DELETE,
  // Spans where the start token is managed by `grammar.js`
  // and the tokens specify the ending token ), }, or ]
  PARENS_SPAN,
  CURLY_BRACKET_SPAN,
  SQUARE_BRACKET_SPAN,
} InlineType;

// What kind of span we should parse.
typedef enum {
  // Only delimited by a single character, for example `[text]`.
  SpanSingle,
  // Only delimited by a curly bracketed tags, for example `{= highlight =}`.
  SpanBracketed,
  // Either single or bracketed, for example `^superscript^}`.
  SpanBracketedAndSingle,
  // Either single or bracketed, but no whitespace next to the single tags.
  // For example `_emphasis_}` (but not `_ emphasis _`).
  SpanBracketedAndSingleNoWhitespace,
} SpanType;

typedef struct {
  InlineType type;
  // Different types may use `data` differently.
  // Spans use it to count how many fallback symbols was returned after the
  // opening tag.
  // Verbatim counts the number of open and closing ticks.
  uint8_t data;
} Inline;

// How the line begins that the next token is on.
//
// `get_column` walks from the start of the line, unless the lexer still knows
// the column, which it forgets when it looks past the end of a token, or when
// another version of the parser moves it. A call of it for each token would make
// the time of a parse grow with the square of the length of a line. So a token
// that ends a line records how the next one begins, and the scanner only asks
// for the column where the next token may be the first of its line.
typedef enum {
  // No token of the scanner says how the line begins, as for the text's first.
  LINE_UNKNOWN,
  // The line begins with whitespace, or is blank or empty. Only a token with
  // whitespace ahead of it may be the first of the line.
  LINE_BEGINS_WITH_WHITESPACE,
  // The line begins with another character, or the scanner has already emitted
  // a token in the middle of it.
  LINE_BEGINS_WITH_TEXT,
  // The scanner's last token on the line is the marker of a list item or of a
  // footnote. A block that begins next is inside that item or footnote.
  LINE_BEGINS_WITH_MARKER,
} LineStart;

// Which block would a line begin that stands by itself? This is what the
// containers around a paragraph ask about its next line. The kinds that none of
// them tells apart, such as a heading and a list item, share `START_OTHER`.
typedef enum {
  START_BLANK,
  START_PARAGRAPH,
  START_BLOCK_QUOTE,
  START_OTHER,
} BlockStart;

typedef struct {
  // Open blocks is a stack of the blocks that haven't been closed.
  // Used to match closing markers or for implicitly closing blocks.
  Array(Block) open_blocks;

  // Open inline is a stack of non-closed inline elements.
  Array(Inline) open_inline;

  // How many BLOCK_CLOSE we should output right now?
  uint8_t blocks_to_close;

  // What's our current block quote level?
  uint8_t block_quote_level;

  // The column of what the scanner reads next at the start of a line: the line's
  // whitespace indent, or past a list marker or a footnote's, the column after it.
  // The `> ` of a block quote starts a new count. Stops at `UINT8_MAX`.
  uint8_t indent;

  // Parser state flags.
  uint8_t state;

  // How the current line begins, a `LineStart`.
  uint8_t line_start;

  // How many characters this scan has advanced past, after the line's
  // indentation. It isn't kept between scans.
  uint32_t advanced;
} Scanner;

// Tracks if a `[` starts an inline link.
// It's used to prune branches where it does not, fixing precedence
// issues with multiple elements inside the destination.
static const uint8_t STATE_BRACKET_STARTS_INLINE_LINK = 1 << 0;
// Tracks if a `[` starts a span (the Djot element).
// It's used to prune branches where it does not, fixing precedence
// issues where the span wasn't chosen despite being closed first.
static const uint8_t STATE_BRACKET_STARTS_SPAN = 1 << 1;
// Tracks if the next table row is a separator row.
static const uint8_t STATE_TABLE_SEPARATOR_NEXT = 1 << 2;

// Set when the previous scanner call emitted `NON_WHITESPACE_CHECK`.
// Used to differentiate between the single and double versions
// of emphasis and strong.
static const uint8_t STATE_AFTER_NON_WHITESPACE_CHECK = 1 << 3;

// Set within a single scan invocation when `consume_whitespace` at the line
// start advanced past at least one whitespace char. Functions that emit
// non-whitespace tokens (e.g. `parse_backtick`) check this and refuse so the
// internal lexer can emit `_whitespace1` for the leading indent first — the
// alternative is the emitted token spanning from the scan-start column (col 0)
// through the indent, swallowing it (e.g. `verbatim_marker_begin` covering
// `  \``). Cleared at the start of every dispatch — single-invocation lifetime.
static const uint8_t STATE_CONSUMED_INDENT_AT_SCAN_START = 1 << 4;

// 2-bit slot: which of `*`/`_` precedes a `[`.
// Needed because they emit a non-whitespace check.
static const uint8_t STATE_PENDING_OPENER_MASK = 3 << 5;

// Gates the block-attribute-trailing bridge so it can't fire after an ordinary
// `>` continuation. Cleared at the next line start.
static const uint8_t STATE_BLOCK_ATTRIBUTE_TRAILING = 1 << 7;

static char pending_opener_marker(uint8_t state) {
  switch (state & STATE_PENDING_OPENER_MASK) {
  case 1 << 5:
    return '*';
  case 2 << 5:
    return '_';
  default:
    return 0;
  }
}

static uint8_t encode_pending_opener(char marker) {
  switch (marker) {
  case '*':
    return 1 << 5;
  case '_':
    return 2 << 5;
  default:
    return 0;
  }
}

static TokenType scan_list_marker_token(Scanner *s, TSLexer *lexer);
static TokenType scan_unordered_list_marker_token(Scanner *s, TSLexer *lexer);
static uint8_t consume_line_with_char_or_whitespace(Scanner *s, TSLexer *lexer,
                                                    char c);

#ifdef DJOT_SCANNER_DEBUG
static char *block_type_s(BlockType t);
static char *token_type_s(TokenType t);
static void dump(Scanner *s, TSLexer *lexer);
static void dump_all_valid_symbols(const bool *valid_symbols);
static void dump_some_valid_symbols(const bool *valid_symbols);
#endif

static inline bool is_ascii_alnum(int32_t c) {
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
         (c >= 'a' && c <= 'z');
}

static bool is_list(BlockType type) {
  switch (type) {
  case LIST_DASH:
  case LIST_STAR:
  case LIST_PLUS:
  case LIST_TASK:
  case LIST_DEFINITION:
  case LIST_DECIMAL_PERIOD:
  case LIST_LOWER_ALPHA_PERIOD:
  case LIST_UPPER_ALPHA_PERIOD:
  case LIST_LOWER_ROMAN_PERIOD:
  case LIST_UPPER_ROMAN_PERIOD:
  case LIST_DECIMAL_PAREN:
  case LIST_LOWER_ALPHA_PAREN:
  case LIST_UPPER_ALPHA_PAREN:
  case LIST_LOWER_ROMAN_PAREN:
  case LIST_UPPER_ROMAN_PAREN:
  case LIST_DECIMAL_PARENS:
  case LIST_LOWER_ALPHA_PARENS:
  case LIST_UPPER_ALPHA_PARENS:
  case LIST_LOWER_ROMAN_PARENS:
  case LIST_UPPER_ROMAN_PARENS:
    return true;
  default:
    return false;
  }
}

static BlockType list_marker_to_block(TokenType type) {
  switch (type) {
  case LIST_MARKER_DASH:
    return LIST_DASH;
  case LIST_MARKER_STAR:
    return LIST_STAR;
  case LIST_MARKER_PLUS:
    return LIST_PLUS;
  case LIST_MARKER_TASK_BEGIN:
    return LIST_TASK;
  case LIST_MARKER_DEFINITION:
    return LIST_DEFINITION;
  case LIST_MARKER_DECIMAL_PERIOD:
    return LIST_DECIMAL_PERIOD;
  case LIST_MARKER_LOWER_ALPHA_PERIOD:
    return LIST_LOWER_ALPHA_PERIOD;
  case LIST_MARKER_UPPER_ALPHA_PERIOD:
    return LIST_UPPER_ALPHA_PERIOD;
  case LIST_MARKER_LOWER_ROMAN_PERIOD:
    return LIST_LOWER_ROMAN_PERIOD;
  case LIST_MARKER_UPPER_ROMAN_PERIOD:
    return LIST_UPPER_ROMAN_PERIOD;
  case LIST_MARKER_DECIMAL_PAREN:
    return LIST_DECIMAL_PAREN;
  case LIST_MARKER_LOWER_ALPHA_PAREN:
    return LIST_LOWER_ALPHA_PAREN;
  case LIST_MARKER_UPPER_ALPHA_PAREN:
    return LIST_UPPER_ALPHA_PAREN;
  case LIST_MARKER_LOWER_ROMAN_PAREN:
    return LIST_LOWER_ROMAN_PAREN;
  case LIST_MARKER_UPPER_ROMAN_PAREN:
    return LIST_UPPER_ROMAN_PAREN;
  case LIST_MARKER_DECIMAL_PARENS:
    return LIST_DECIMAL_PARENS;
  case LIST_MARKER_LOWER_ALPHA_PARENS:
    return LIST_LOWER_ALPHA_PARENS;
  case LIST_MARKER_UPPER_ALPHA_PARENS:
    return LIST_UPPER_ALPHA_PARENS;
  case LIST_MARKER_LOWER_ROMAN_PARENS:
    return LIST_LOWER_ROMAN_PARENS;
  case LIST_MARKER_UPPER_ROMAN_PARENS:
    return LIST_UPPER_ROMAN_PARENS;
  default:
#ifdef DJOT_SCANNER_DEBUG
    assert(false);
#endif
    return LIST_DASH;
  }
}

static bool is_alpha_list(BlockType type) {

  switch (type) {
  case LIST_LOWER_ALPHA_PERIOD:
  case LIST_LOWER_ALPHA_PAREN:
  case LIST_LOWER_ALPHA_PARENS:
  case LIST_UPPER_ALPHA_PERIOD:
  case LIST_UPPER_ALPHA_PAREN:
  case LIST_UPPER_ALPHA_PARENS:
    return true;
  default:
    return false;
  }
}

static bool any_ordered_list_marker(const bool *valid_symbols) {
  return valid_symbols[LIST_MARKER_DECIMAL_PERIOD] ||
         valid_symbols[LIST_MARKER_LOWER_ALPHA_PERIOD] ||
         valid_symbols[LIST_MARKER_UPPER_ALPHA_PERIOD] ||
         valid_symbols[LIST_MARKER_LOWER_ROMAN_PERIOD] ||
         valid_symbols[LIST_MARKER_UPPER_ROMAN_PERIOD] ||
         valid_symbols[LIST_MARKER_DECIMAL_PAREN] ||
         valid_symbols[LIST_MARKER_LOWER_ALPHA_PAREN] ||
         valid_symbols[LIST_MARKER_UPPER_ALPHA_PAREN] ||
         valid_symbols[LIST_MARKER_LOWER_ROMAN_PAREN] ||
         valid_symbols[LIST_MARKER_UPPER_ROMAN_PAREN] ||
         valid_symbols[LIST_MARKER_DECIMAL_PARENS] ||
         valid_symbols[LIST_MARKER_LOWER_ALPHA_PARENS] ||
         valid_symbols[LIST_MARKER_UPPER_ALPHA_PARENS] ||
         valid_symbols[LIST_MARKER_LOWER_ROMAN_PARENS] ||
         valid_symbols[LIST_MARKER_UPPER_ROMAN_PARENS];
}

static void advance(Scanner *s, TSLexer *lexer) {
  bool newline = lexer->lookahead == '\n';
  s->advanced += 1;
  lexer->advance(lexer, false);
  // Carriage returns should simply be ignored. One right after a newline belongs
  // to a blank line, though, and a token that ends with the newline shouldn't
  // take it: the blank line would then no longer start at column 0.
  if (!newline && lexer->lookahead == '\r') {
    lexer->advance(lexer, false);
  }
}

static bool is_whitespace_or_end_next(TSLexer *lexer) {
  switch (lexer->lookahead) {
  case ' ':
  case '\t':
  case '\r':
  case '\n':
    return true;
  default:
    return lexer->eof(lexer);
  }
}

// How the line begins whose first character is the lookahead.
static LineStart line_start_next(TSLexer *lexer) {
  return is_whitespace_or_end_next(lexer) ? LINE_BEGINS_WITH_WHITESPACE
                                          : LINE_BEGINS_WITH_TEXT;
}

// Record how the line begins that follows a token which ends a line.
static void begin_line(Scanner *s, LineStart line_start) {
  if (s->state & STATE_BLOCK_ATTRIBUTE_TRAILING) {
    // The scan at the start of the line clears this.
    s->line_start = LINE_UNKNOWN;
    return;
  }
  s->line_start = line_start;
  if (line_start == LINE_BEGINS_WITH_TEXT) {
    // What a scan at the start of the line would otherwise find out.
    s->indent = 0;
  }
}

static uint8_t consume_chars(Scanner *s, TSLexer *lexer, char c) {
  uint8_t count = 0;
  while (lexer->lookahead == c) {
    advance(s, lexer);
    ++count;
  }
  return count;
}

// Add to a column. Every column past the 8 bits is the last one, `UINT8_MAX`.
static uint8_t add_columns(uint8_t column, uint32_t count) {
  return count < (uint32_t)(UINT8_MAX - column) ? column + count : UINT8_MAX;
}

static uint8_t consume_whitespace(Scanner *s, TSLexer *lexer) {
  uint8_t indent = 0;
  for (;;) {
    if (lexer->lookahead == ' ') {
      advance(s, lexer);
      indent = add_columns(indent, 1);
    } else if (lexer->lookahead == '\r') {
      advance(s, lexer);
    } else if (lexer->lookahead == '\t') {
      advance(s, lexer);
      indent = add_columns(indent, 4);
    } else {
      break;
    }
  }
  return indent;
}

static void push_block(Scanner *s, BlockType type, uint8_t data) {
  Block b = {type, data};
  array_push(&s->open_blocks, b);
}

static void push_inline(Scanner *s, InlineType type, uint8_t data) {
  Inline e = {type, data};
  array_push(&s->open_inline, e);
}

// True when opening one more inline span would make the serialized state
// exceed the buffer (5 scalars + block count + 2 bytes per block + 2 per
// inline). Such depth can't be a valid document, so callers fall back to text.
static bool inline_stack_full(const Scanner *s) {
  size_t needed = 6 + 2 * s->open_blocks.size + 2 * (s->open_inline.size + 1);
  return needed > TREE_SITTER_SERIALIZATION_BUFFER_SIZE;
}

static void remove_block(Scanner *s) {
  if (s->open_blocks.size > 0) {
    --s->open_blocks.size;
    if (s->blocks_to_close > 0) {
      --s->blocks_to_close;
    }
  }
}

static void remove_inline(Scanner *s) {
  if (s->open_inline.size > 0) {
    --s->open_inline.size;
  }
}

static Block *peek_block(Scanner *s) {
  if (s->open_blocks.size > 0) {
    return array_back(&s->open_blocks);
  } else {
    return NULL;
  }
}

static Inline *peek_inline(Scanner *s) {
  if (s->open_inline.size > 0) {
    return array_back(&s->open_inline);
  } else {
    return NULL;
  }
}

static bool disallow_newline(Block *top) {
  if (!top)
    return false;

  switch (top->type) {
  case TABLE_ROW:
  case LINK_REF_DEF:
    return true;
  default:
    return false;
  }
}

// How many blocks from the top of the stack can we find a matching block?
// If it's directly on the top, returns 1.
// If it cannot be found, returns 0.
static size_t number_of_blocks_from_top(Scanner *s, BlockType type,
                                        uint8_t level) {
  for (int i = s->open_blocks.size - 1; i >= 0; --i) {
    Block *b = array_get(&s->open_blocks, i);
    if (b->type == type && b->data == level) {
      return s->open_blocks.size - i;
    }
  }
  return 0;
}

// Which open div does a bare fence with this many colons close, counted from
// the top of the stack as in `number_of_blocks_from_top`?
//
// The containers are asked outermost first, so it's the outermost div whose own
// fence isn't longer. Every block in that div ends with it. A div around a
// block quote whose marker is before the fence sees that marker, and not the
// fence.
static size_t closed_div_from_top(Scanner *s, uint8_t colons) {
  size_t from_top = 0;
  for (size_t i = 0; i < s->open_blocks.size; ++i) {
    Block *b = array_get(&s->open_blocks, i);
    if (b->type == BLOCK_QUOTE && b->data <= s->block_quote_level) {
      from_top = 0;
    } else if (from_top == 0 && b->type == DIV && b->data <= colons) {
      from_top = s->open_blocks.size - i;
    }
  }
  return from_top;
}

static Block *find_block(Scanner *s, BlockType type) {
  for (int i = s->open_blocks.size - 1; i >= 0; --i) {
    Block *b = array_get(&s->open_blocks, i);
    if (b->type == type) {
      return b;
    }
  }
  return NULL;
}

static Block *find_list(Scanner *s) {
  for (int i = s->open_blocks.size - 1; i >= 0; --i) {
    Block *b = array_get(&s->open_blocks, i);
    if (is_list(b->type)) {
      return b;
    }
  }
  return NULL;
}

// Does a list's item or a footnote take the line by its indentation?
//
// `s->indent` counts from the last `>` that the scanner has passed on the line,
// so it says nothing before the `>` of a block quote around the item. Past the
// `>` of a block quote inside the item, the item has taken the line.
static bool takes_indentation(Scanner *s, const Block *item) {
  uint8_t level = 0;
  for (const Block *b = array_get(&s->open_blocks, 0); b != item; ++b) {
    level += b->type == BLOCK_QUOTE;
  }
  return level < s->block_quote_level ||
         (level == s->block_quote_level && s->indent >= item->data);
}

// Mark that we should close `count` blocks.
// This call will only emit a single BLOCK_CLOSE token,
// the other are emitted in `handle_blocks_to_close`.
static void close_blocks(Scanner *s, TSLexer *lexer, size_t count) {
#ifdef DJOT_SCANNER_DEBUG
  assert(s->open_blocks.size > 0);
#endif
  if (s->open_blocks.size > 0) {
    remove_block(s);
    s->blocks_to_close = s->blocks_to_close + count - 1;
  }
  lexer->result_symbol = BLOCK_CLOSE;
}

// Output BLOCK_CLOSE tokens, delegated from previous iteration.
static bool handle_blocks_to_close(Scanner *s, TSLexer *lexer) {
  if (s->open_blocks.size == 0) {
    return false;
  }

  // If we reach eof with open blocks, we should close them all.
  if (lexer->eof(lexer) || s->blocks_to_close > 0) {
    lexer->result_symbol = BLOCK_CLOSE;
    remove_block(s);
    return true;
  } else {
    return false;
  }
}

static bool scan_eof_or_blankline(Scanner *s, TSLexer *lexer) {
  if (lexer->eof(lexer)) {
    return true;
    // We've already parsed any leading whitespace in the beginning of the
    // scan function.
  } else if (lexer->lookahead == '\n') {
    advance(s, lexer);
    return true;
  } else {
    return false;
  }
}

static bool scan_identifier(Scanner *s, TSLexer *lexer) {
  bool any_scanned = false;
  while (!lexer->eof(lexer)) {
    if (is_ascii_alnum(lexer->lookahead) || lexer->lookahead == '-' ||
        lexer->lookahead == '_') {
      any_scanned = true;
      advance(s, lexer);
    } else {
      return any_scanned;
    }
  }
  return any_scanned;
}

static bool scan_until_unescaped(Scanner *s, TSLexer *lexer, char c) {
  while (!lexer->eof(lexer)) {
    if (lexer->lookahead == c) {
      return true;
    } else if (lexer->lookahead == '\\') {
      advance(s, lexer);
    }
    advance(s, lexer);
  }
  return false;
}

static bool parse_indented_content_spacer(Scanner *s, TSLexer *lexer,
                                          bool is_newline) {
  if (is_newline) {
    advance(s, lexer);
    lexer->mark_end(lexer);
    begin_line(s, line_start_next(lexer));
  }
  lexer->result_symbol = INDENTED_CONTENT_SPACER;
  return true;
}

// Close open list if list markers are different.
static bool parse_list_item_continuation(Scanner *s, TSLexer *lexer) {
  Block *list = find_list(s);
  if (!list) {
    return false;
  }

  if (!takes_indentation(s, list)) {
    return false;
  }

  // At EOF there's nothing left to continue into. Falling through lets
  // `parse_list_item_end` (or `handle_blocks_to_close`) close the list
  // cleanly so the document reduces, instead of shifting a continuation
  // token that leaves the parser expecting more block content.
  if (lexer->eof(lexer)) {
    return false;
  }

  lexer->mark_end(lexer);
  lexer->result_symbol = LIST_ITEM_CONTINUATION;
  return true;
}

// Close a block inside a list.
// They should be closed if indentation is too little.
static bool close_list_nested_block_if_needed(Scanner *s, TSLexer *lexer,
                                              bool non_newline) {
  if (s->open_blocks.size == 0) {
    return false;
  }

  // No open inline at block boundary.
  if (s->open_inline.size > 0) {
    return false;
  }

  Block *top = peek_block(s);
  Block *list = find_list(s);

  // If we're in a block that's in a list
  // we should check the indentation level,
  // and if it's less than the current list, we need to close that block.
  if (non_newline && list && list != top) {
    if (!takes_indentation(s, list)) {
      lexer->result_symbol = BLOCK_CLOSE;
      remove_block(s);
      return true;
    }
  }

  return false;
}

static bool close_different_list_if_needed(Scanner *s, TSLexer *lexer,
                                           Block *list, TokenType list_marker) {
  // No open inline at block boundary.
  if (s->open_inline.size > 0) {
    return false;
  }
  if (list_marker != IGNORED) {
    BlockType to_open = list_marker_to_block(list_marker);
    if (list->type != to_open) {
      lexer->result_symbol = BLOCK_CLOSE;
      remove_block(s);
      return true;
    }
  }
  return false;
}

// Check if we're starting a list of a different type and close the open one.
static bool try_close_different_typed_list(Scanner *s, TSLexer *lexer,
                                           TokenType ordered_list_marker) {
  if (s->open_blocks.size == 0) {
    return false;
  }

  Block *top = peek_block(s);
  if (top->type == CODE_BLOCK) {
    return false;
  }
  Block *list = find_list(s);

  // If we're about to open a list of a different type, we
  // need to close the previous list.
  if (list) {
    if (close_different_list_if_needed(s, lexer, list, ordered_list_marker)) {
      return true;
    }
    // An earlier scan may have skipped what comes before the marker.
    if (s->advanced > 0) {
      return false;
    }
    TokenType other_list_marker = scan_unordered_list_marker_token(s, lexer);
    if (close_different_list_if_needed(s, lexer, list, other_list_marker)) {
      return true;
    }
  }

  return false;
}

static bool scan_div_marker(Scanner *s, TSLexer *lexer, uint8_t *colons,
                            size_t *from_top) {
  *colons = consume_chars(s, lexer, ':');
  if (*colons < 3) {
    return false;
  }
  *from_top = closed_div_from_top(s, *colons);
  return true;
}

static bool is_div_marker_next(Scanner *s, TSLexer *lexer) {
  uint8_t colons;
  size_t from_top;
  return scan_div_marker(s, lexer, &colons, &from_top);
}

// Try to close an open verbatim implicitly
// (should happen on a newline).
static bool try_implicit_close_verbatim(Scanner *s, TSLexer *lexer) {
  Inline *top = peek_inline(s);
  if (!top || top->type != VERBATIM) {
    return false;
  }
  if (top->data > 0) {
    remove_inline(s);
    lexer->result_symbol = VERBATIM_END;
    return true;
  } else {
    return false;
  }
}

// Parsing verbatim content is also responsible for parsing VERBATIM_END.
static bool parse_verbatim_content(Scanner *s, TSLexer *lexer) {
  Inline *top = peek_inline(s);
  if (!top || top->type != VERBATIM) {
    return false;
  }

  // Does the content end at the start of a later line than it begins on?
  bool at_line_start = false;

  while (!lexer->eof(lexer)) {
    if (lexer->lookahead == '\n') {
      // We should only end verbatim if the paragraph is ended by a
      // blankline.

      // Advance over the first newline.
      advance(s, lexer);
      // Remove any whitespace on the next line.
      uint8_t whitespace = consume_whitespace(s, lexer);
      if (lexer->eof(lexer) || lexer->lookahead == '\n') {
        // Found a blankline, meaning the paragraph containing the varbatim
        // should be closed. So now we can close the verbatim.
        break;
      } else {
        // No blankline, continue parsing.
        lexer->mark_end(lexer);
        at_line_start = whitespace == 0;
      }
    } else if (lexer->lookahead == '`') {
      // If we find a `, we need to count them to see if we should stop.
      uint8_t current = consume_chars(s, lexer, '`');
      if (current == top->data) {
        // We found a matching number of `, stop content parsing.
        break;
      } else {
        // Found a number of ` that doesn't match the start,
        // we should consume them.
        lexer->mark_end(lexer);
        at_line_start = false;
      }
    } else {
      // Non-` token found, this we should consume.
      advance(s, lexer);
      lexer->mark_end(lexer);
      at_line_start = false;
    }
  }

  if (at_line_start) {
    begin_line(s, LINE_BEGINS_WITH_TEXT);
  }

  // Scanned all the verbatim.
  lexer->result_symbol = VERBATIM_CONTENT;
  return true;
}

// A closing code fence must be bare; an info string after the ticks means it
// can't close, so the line is content.
static bool fence_has_info_string(Scanner *s, TSLexer *lexer) {
  while (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
    advance(s, lexer);
  }
  return lexer->lookahead != '\n' && lexer->lookahead != '\r' &&
         !lexer->eof(lexer);
}

static bool try_end_code_block(Scanner *s, TSLexer *lexer, uint8_t ticks) {
  Block *top = peek_block(s);
  if (!top || top->type != CODE_BLOCK) {
    return false;
  }
  if (top->data != ticks) {
    return false;
  }
  if (fence_has_info_string(s, lexer)) {
    return false;
  }
  remove_block(s);
  lexer->mark_end(lexer);
  lexer->result_symbol = CODE_BLOCK_END;
  return true;
}

static bool try_close_code_block(Scanner *s, TSLexer *lexer, uint8_t ticks) {
  Block *top = peek_block(s);
  if (!top || top->type != CODE_BLOCK) {
    return false;
  }
  if (top->data != ticks) {
    return false;
  }
  if (fence_has_info_string(s, lexer)) {
    return false;
  }
  lexer->result_symbol = BLOCK_CLOSE;
  return true;
}

static bool try_begin_code_block(Scanner *s, TSLexer *lexer, uint8_t ticks) {
  Block *top = peek_block(s);
  if (top && top->type == CODE_BLOCK) {
    return false;
  }
  push_block(s, CODE_BLOCK, ticks);
  lexer->mark_end(lexer);
  lexer->result_symbol = CODE_BLOCK_BEGIN;
  return true;
}

static bool parse_backtick(Scanner *s, TSLexer *lexer,
                           const bool *valid_symbols) {
  if (!valid_symbols[CODE_BLOCK_BEGIN] && !valid_symbols[CODE_BLOCK_END] &&
      !valid_symbols[BLOCK_CLOSE] && !valid_symbols[VERBATIM_BEGIN] &&
      !valid_symbols[VERBATIM_END]) {
    return false;
  }

  uint8_t ticks = consume_chars(s, lexer, '`');
  if (ticks == 0) {
    return false;
  }

  if (ticks >= 3) {
    if (valid_symbols[CODE_BLOCK_END] && try_end_code_block(s, lexer, ticks)) {
      return true;
    }
    if (valid_symbols[BLOCK_CLOSE] && try_close_code_block(s, lexer, ticks)) {
      return true;
    }
    if (valid_symbols[CODE_BLOCK_BEGIN] &&
        try_begin_code_block(s, lexer, ticks)) {
      return true;
    }
  }

  // Verbatim is not allowed to consume indent spaces.
  if (s->state & STATE_CONSUMED_INDENT_AT_SCAN_START) {
    return false;
  }

  Inline *top = peek_inline(s);
  if (valid_symbols[VERBATIM_END] && top && top->type == VERBATIM) {
    remove_inline(s);
    lexer->mark_end(lexer);
    lexer->result_symbol = VERBATIM_END;
    return true;
  }
  if (valid_symbols[VERBATIM_BEGIN]) {
    lexer->mark_end(lexer);
    lexer->result_symbol = VERBATIM_BEGIN;
    push_inline(s, VERBATIM, ticks);
    return true;
  }
  return false;
}

// Scan a '+ ' or similar.
static bool scan_bullet_list_marker(Scanner *s, TSLexer *lexer, char marker) {
  if (lexer->lookahead != marker) {
    return false;
  }
  advance(s, lexer);
  if (lexer->lookahead != ' ') {
    return false;
  }
  advance(s, lexer);
  return true;
}

// Scan a `> ` or `>\n`.
static bool scan_block_quote_marker(Scanner *s, TSLexer *lexer,
                                    bool *ending_newline) {
  if (lexer->lookahead != '>') {
    return false;
  }
  advance(s, lexer);

  // Carriage returns should be ignored.
  if (lexer->lookahead == '\r') {
    advance(s, lexer);
  }
  if (lexer->lookahead == ' ') {
    advance(s, lexer);
    return true;
  } else if (lexer->lookahead == '\n') {
    advance(s, lexer);
    *ending_newline = true;
    return true;
  } else {
    return false;
  }
}

static uint8_t scan_block_quote_markers(Scanner *s, TSLexer *lexer,
                                        bool *ending_newline) {
  uint8_t marker_count = 0;
  while (scan_block_quote_marker(s, lexer, ending_newline)) {
    ++marker_count;
    if (*ending_newline) {
      break;
    }
  }
  return marker_count;
}

static void output_block_quote_continuation(Scanner *s, TSLexer *lexer,
                                            uint8_t marker_count,
                                            bool ending_newline) {
  // It's important to always clear the stored level on newlines.
  if (ending_newline) {
    s->block_quote_level = 0;
  } else {
    s->block_quote_level = marker_count;
  }
  lexer->result_symbol = BLOCK_QUOTE_CONTINUATION;
}

// May a block begin here? A code block takes its lines whole, and inside a
// paragraph only inline elements begin.
static bool may_begin_block(Scanner *s, const bool *valid_symbols) {
  Block *top = peek_block(s);
  return s->open_inline.size == 0 && !(top && top->type == CODE_BLOCK) &&
         (valid_symbols[BLOCK_QUOTE_BEGIN] || !valid_symbols[VERBATIM_BEGIN]);
}

// Parse block quote related things.
//
// It's made complicated by the need to match nested quotes,
// but we still want to keep block quotes separated,
// so we can't match '> > ' in one go, but in multiple passes.
//
// We also need to close any contained paragraphs if there's a mismatch of
// quote indentation, or if there's an "empty line" (only > on a line).
//
// And we also need to close open blocks when we go down a nesting level.
static bool parse_block_quote(Scanner *s, TSLexer *lexer,
                              const bool *valid_symbols) {
  if (!valid_symbols[BLOCK_QUOTE_BEGIN] &&
      !valid_symbols[BLOCK_QUOTE_CONTINUATION] && !valid_symbols[BLOCK_CLOSE] &&
      !valid_symbols[CLOSE_PARAGRAPH]) {
    return false;
  }

  bool ending_newline = false;
  // A valid marker is a '> ' or '>\n'.
  bool has_marker = scan_block_quote_marker(s, lexer, &ending_newline);

  // Treat an empty `> ` line like `>\n` (consume its newline); else a
  // following list/table mis-attaches the orphaned newline.
  if (has_marker && !ending_newline) {
    if (lexer->lookahead == '\r') {
      advance(s, lexer);
    }
    if (lexer->lookahead == '\n') {
      advance(s, lexer);
      ending_newline = true;
    }
  }

  // No open inline at block boundary.
  bool any_open_inline = s->open_inline.size > 0;

  // If we have a marker but with an empty line,
  // we need to close the paragraph.
  if (has_marker && ending_newline && !any_open_inline &&
      valid_symbols[CLOSE_PARAGRAPH]) {
    lexer->result_symbol = CLOSE_PARAGRAPH;
    return true;
  }

  // Store nesting level on the scanner, to keep it between runs
  // in the case of multiple `>`, like `> > > txt`.
  uint8_t marker_count = s->block_quote_level + has_marker;
  size_t matching_block_pos =
      number_of_blocks_from_top(s, BLOCK_QUOTE, marker_count);
  Block *highest_block_quote = find_block(s, BLOCK_QUOTE);

  // There's an open block quote with a higher nesting level.
  if (highest_block_quote && marker_count < highest_block_quote->data &&
      !any_open_inline) {
    // Close the paragraph, but allow lazy continuation (without any `>`).
    if (valid_symbols[CLOSE_PARAGRAPH] && has_marker) {
      lexer->result_symbol = CLOSE_PARAGRAPH;
      return true;
    }
    if (valid_symbols[BLOCK_CLOSE]) {
      // We may need to close more than one block (nested block quotes, lists,
      // divs, etc).
      size_t close_pos =
          number_of_blocks_from_top(s, BLOCK_QUOTE, marker_count + 1);
      close_blocks(s, lexer, close_pos);
      return true;
    }
  }

  // If we should continue an open block quote.
  if (has_marker && matching_block_pos != 0) {
    // A continuation right before a table row continues the table; a non-row
    // line (`> q`) ends it instead.
    if (valid_symbols[TABLE_CONTINUES] && lexer->lookahead == '|') {
      lexer->mark_end(lexer);
      if (ending_newline) {
        begin_line(s, line_start_next(lexer));
      }
      s->block_quote_level = ending_newline ? 0 : marker_count;
      lexer->result_symbol = TABLE_CONTINUES;
      return true;
    }
    if (valid_symbols[BLOCK_QUOTE_CONTINUATION]) {
      lexer->mark_end(lexer);
      if (ending_newline) {
        begin_line(s, line_start_next(lexer));
      } else {
        s->indent = consume_whitespace(s, lexer);
        // The marker takes in the spaces before a block, as the first one of a
        // block quote does.
        if (lexer->lookahead != '\n' && may_begin_block(s, valid_symbols)) {
          lexer->mark_end(lexer);
        }
      }
      output_block_quote_continuation(s, lexer, marker_count, ending_newline);
      return true;
    }
  }

  // Don't open a new block quote for a marker with just a space and following
  // newline:
  //
  //    >
  //
  //    a
  //
  // (with a space after the `>`)
  uint8_t indent = 0;
  if (has_marker && valid_symbols[BLOCK_QUOTE_BEGIN] && !any_open_inline) {
    bool marker_line_empty;
    if (ending_newline) {
      // The `>\n` form: scan_block_quote_marker already consumed the marker's
      // trailing.
      marker_line_empty = true;
    } else {
      // The `> ` form: lookahead is at the first char after the trailing space.
      // we're at end of line.
      indent = consume_whitespace(s, lexer);
      if (lexer->lookahead == '\n') {
        advance(s, lexer);
        marker_line_empty = true;
      } else {
        marker_line_empty = lexer->eof(lexer);
      }
    }
    if (marker_line_empty) {
      // Skip a run of empty `>` lines; only refuse the quote if it's empty all
      // the way down (else `>\n>\n` opens a contentless quote and ERRORs).
      lexer->mark_end(lexer);
      LineStart line_start = line_start_next(lexer);
      bool has_content;
      for (;;) {
        consume_whitespace(s, lexer);
        if (lexer->lookahead == '>') {
          advance(s, lexer);
          if (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
            advance(s, lexer);
          }
          if (lexer->lookahead == '\n') {
            advance(s, lexer);
            continue;
          }
          has_content = !lexer->eof(lexer);
          break;
        }
        has_content = lexer->lookahead != '\n' && !lexer->eof(lexer);
        break;
      }
      if (!has_content) {
        return false;
      }
      push_block(s, BLOCK_QUOTE, marker_count);
      s->block_quote_level = ending_newline ? 0 : marker_count;
      begin_line(s, line_start);
      lexer->result_symbol = BLOCK_QUOTE_BEGIN;
      return true;
    }
  }

  // Finally, start a new block quote if there's any marker.
  if (valid_symbols[BLOCK_QUOTE_BEGIN] && has_marker) {
    push_block(s, BLOCK_QUOTE, marker_count);
    lexer->mark_end(lexer);
    // It's important to always clear the stored level on newlines.
    if (ending_newline) {
      s->block_quote_level = 0;
      begin_line(s, line_start_next(lexer));
    } else {
      s->block_quote_level = marker_count;
      s->indent = indent;
    }
    lexer->result_symbol = BLOCK_QUOTE_BEGIN;
    return true;
  }

  return false;
}

static bool is_decimal(char c) { return '0' <= c && c <= '9'; }
static bool is_lower_alpha(char c) { return 'a' <= c && c <= 'z'; }
static bool is_upper_alpha(char c) { return 'A' <= c && c <= 'Z'; }
static bool is_lower_roman(char c) {
  switch (c) {
  case 'i':
  case 'v':
  case 'x':
  case 'l':
  case 'c':
  case 'd':
  case 'm':
    return true;
  default:
    return false;
  }
}
static bool is_upper_roman(char c) {
  switch (c) {
  case 'I':
  case 'V':
  case 'X':
  case 'L':
  case 'C':
  case 'D':
  case 'M':
    return true;
  default:
    return false;
  }
}

static bool matches_ordered_list(OrderedListType type, char c) {
  switch (type) {
  case DECIMAL:
    return is_decimal(c);
  case LOWER_ALPHA:
    return is_lower_alpha(c);
  case UPPER_ALPHA:
    return is_upper_alpha(c);
  case LOWER_ROMAN:
    return is_lower_roman(c);
  case UPPER_ROMAN:
    return is_upper_roman(c);
  default:
    return false;
  }
}

static bool scan_ordered_list_type(Scanner *s, TSLexer *lexer,
                                   OrderedListType *res) {
  bool can_be_decimal = true;
  uint8_t scanned_decimal = 0;
  bool can_be_lower_roman = true;
  uint8_t scanned_lower_roman = 0;
  bool can_be_upper_roman = true;
  uint8_t scanned_upper_roman = 0;
  bool can_be_lower_alpha = true;
  uint8_t scanned_lower_alpha = 0;
  bool can_be_upper_alpha = true;
  uint8_t scanned_upper_alpha = 0;

  while (!lexer->eof(lexer)) {
    char c = lexer->lookahead;

    if (can_be_decimal) {
      if (matches_ordered_list(DECIMAL, c)) {
        ++scanned_decimal;
      } else {
        can_be_decimal = false;
      }
    }
    if (can_be_lower_roman) {
      if (matches_ordered_list(LOWER_ROMAN, c)) {
        ++scanned_lower_roman;
      } else {
        can_be_lower_roman = false;
      }
    }
    if (can_be_upper_roman) {
      if (matches_ordered_list(UPPER_ROMAN, c)) {
        ++scanned_upper_roman;
      } else {
        can_be_upper_roman = false;
      }
    }
    if (can_be_lower_alpha) {
      if (matches_ordered_list(LOWER_ALPHA, c)) {
        ++scanned_lower_alpha;
      } else {
        can_be_lower_alpha = false;
      }
    }
    if (can_be_upper_alpha) {
      if (matches_ordered_list(UPPER_ALPHA, c)) {
        ++scanned_upper_alpha;
      } else {
        can_be_upper_alpha = false;
      }
    }
    if (!can_be_decimal && !can_be_lower_roman && !can_be_upper_roman &&
        !can_be_lower_alpha && !can_be_upper_alpha) {
      break;
    }

    advance(s, lexer);
  }

  if (scanned_decimal > 0) {
    *res = DECIMAL;
    return true;
  }

  // If we're already inside an alpha list then we should
  // prioritize to continue the alpha list, otherwise we should
  // prioritize roman lists.
  Block *top = peek_block(s);
  bool inside_alpha_list = top && is_alpha_list(top->type);

  if (inside_alpha_list) {
    // Alpha lists are only a single letter wide.
    if (scanned_lower_alpha == 1) {
      *res = LOWER_ALPHA;
      return true;
    }
    if (scanned_upper_alpha == 1) {
      *res = UPPER_ALPHA;
      return true;
    }
  }

  // Note that we don't check if marker is a valid roman numeral.
  if (scanned_lower_roman > 0) {
    *res = LOWER_ROMAN;
    return true;
  }
  if (scanned_upper_roman > 0) {
    *res = UPPER_ROMAN;
    return true;
  }

  if (scanned_lower_alpha == 1) {
    *res = LOWER_ALPHA;
    return true;
  }
  if (scanned_upper_alpha == 1) {
    *res = UPPER_ALPHA;
    return true;
  }
  return false;
}

static TokenType scan_ordered_list_marker_token_type(Scanner *s,
                                                     TSLexer *lexer) {
  // A marker can be `(a)` or `a)`.
  bool surrounding_parens = false;
  if (lexer->lookahead == '(') {
    surrounding_parens = true;
    advance(s, lexer);
  }

  OrderedListType list_type;
  if (!scan_ordered_list_type(s, lexer, &list_type)) {
    return IGNORED;
  }

  switch (lexer->lookahead) {
  case ')':
    advance(s, lexer);
    if (surrounding_parens) {
      // (a)
      switch (list_type) {
      case DECIMAL:
        return LIST_MARKER_DECIMAL_PARENS;
      case LOWER_ALPHA:
        return LIST_MARKER_LOWER_ALPHA_PARENS;
      case UPPER_ALPHA:
        return LIST_MARKER_UPPER_ALPHA_PARENS;
      case LOWER_ROMAN:
        return LIST_MARKER_LOWER_ROMAN_PARENS;
      case UPPER_ROMAN:
        return LIST_MARKER_UPPER_ROMAN_PARENS;
      default:
        return IGNORED;
      }
    } else {
      // a)
      switch (list_type) {
      case DECIMAL:
        return LIST_MARKER_DECIMAL_PAREN;
      case LOWER_ALPHA:
        return LIST_MARKER_LOWER_ALPHA_PAREN;
      case UPPER_ALPHA:
        return LIST_MARKER_UPPER_ALPHA_PAREN;
      case LOWER_ROMAN:
        return LIST_MARKER_LOWER_ROMAN_PAREN;
      case UPPER_ROMAN:
        return LIST_MARKER_UPPER_ROMAN_PAREN;
      default:
        return IGNORED;
      }
    }
  case '.':
    // a.
    advance(s, lexer);
    switch (list_type) {
    case DECIMAL:
      return LIST_MARKER_DECIMAL_PERIOD;
    case LOWER_ALPHA:
      return LIST_MARKER_LOWER_ALPHA_PERIOD;
    case UPPER_ALPHA:
      return LIST_MARKER_UPPER_ALPHA_PERIOD;
    case LOWER_ROMAN:
      return LIST_MARKER_LOWER_ROMAN_PERIOD;
    case UPPER_ROMAN:
      return LIST_MARKER_UPPER_ROMAN_PERIOD;
    default:
      return IGNORED;
    }
  default:
    return IGNORED;
  }
}

static TokenType scan_ordered_list_marker_token(Scanner *s, TSLexer *lexer) {
  TokenType res = scan_ordered_list_marker_token_type(s, lexer);
  if (res == IGNORED) {
    return res;
  }

  if (lexer->lookahead == ' ') {
    advance(s, lexer);
    return res;
  } else {
    return IGNORED;
  }
}

// Scans a task marker box, e.g. `[x] `.
static bool scan_task_list_marker(Scanner *s, TSLexer *lexer) {
  if (lexer->lookahead != '[') {
    return false;
  }
  advance(s, lexer);
  if (lexer->lookahead != 'x' && lexer->lookahead != 'X' &&
      lexer->lookahead != ' ') {
    return false;
  }
  advance(s, lexer);
  if (lexer->lookahead != ']') {
    return false;
  }
  advance(s, lexer);
  return lexer->lookahead == ' ';
}

static TokenType scan_unordered_list_marker_token(Scanner *s, TSLexer *lexer) {
  // A task marker token can be started with any of `-`, `*`, or `+` and
  // still be of the same type.
  if (scan_bullet_list_marker(s, lexer, '-')) {
    if (scan_task_list_marker(s, lexer)) {
      return LIST_MARKER_TASK_BEGIN;
    } else {
      return LIST_MARKER_DASH;
    }
  }
  if (scan_bullet_list_marker(s, lexer, '*')) {
    if (scan_task_list_marker(s, lexer)) {
      return LIST_MARKER_TASK_BEGIN;
    } else {
      return LIST_MARKER_STAR;
    }
  }
  if (scan_bullet_list_marker(s, lexer, '+')) {
    if (scan_task_list_marker(s, lexer)) {
      return LIST_MARKER_TASK_BEGIN;
    } else {
      return LIST_MARKER_PLUS;
    }
  }
  if (scan_bullet_list_marker(s, lexer, ':')) {
    return LIST_MARKER_DEFINITION;
  }
  return IGNORED;
}

static TokenType scan_list_marker_token(Scanner *s, TSLexer *lexer) {
  TokenType unordered = scan_unordered_list_marker_token(s, lexer);
  if (unordered != IGNORED) {
    return unordered;
  }
  return scan_ordered_list_marker_token(s, lexer);
}

// Scan the marker of a list's next item. A line such as `- - -` begins with one
// too, but it's a thematic break, which ends the list.
static TokenType scan_next_item_marker(Scanner *s, TSLexer *lexer) {
  char marker = lexer->lookahead;
  if (marker != '-' && marker != '*') {
    return scan_list_marker_token(s, lexer);
  }
  if (!scan_bullet_list_marker(s, lexer, marker)) {
    return IGNORED;
  }
  if (lexer->lookahead == '[') {
    if (scan_task_list_marker(s, lexer)) {
      return LIST_MARKER_TASK_BEGIN;
    }
  } else if (consume_line_with_char_or_whitespace(s, lexer, marker) >= 2) {
    return IGNORED;
  }
  return marker == '-' ? LIST_MARKER_DASH : LIST_MARKER_STAR;
}

static bool scan_list_marker(Scanner *s, TSLexer *lexer) {
  TokenType marker = scan_list_marker_token(s, lexer);
  return marker != IGNORED;
}

// Can we scan a block closing marker?
// For example, if we see a valid div marker.
static bool scan_containing_block_closing_marker(Scanner *s, TSLexer *lexer) {
  return is_div_marker_next(s, lexer) || scan_list_marker(s, lexer);
}

// May a list's item or a footnote begin here? At the last column that the scanner
// counts, it couldn't tell the item from one inside it, so the marker is text.
static bool may_begin_item(Scanner *s) { return s->indent < UINT8_MAX; }

// Begin an item of a list, whose marker takes up `width` columns with the
// spaces after it. An item takes the lines that are indented more than its
// marker, so a marker with less continues the open list, and one with more
// begins a list inside the item.
static void ensure_list_open(Scanner *s, BlockType type, uint8_t width) {
  uint8_t indent = s->indent + 1;
  s->line_start = LINE_BEGINS_WITH_MARKER;
  s->indent = add_columns(s->indent, width);
  Block *top = peek_block(s);
  // Found a list with the same type, whose item doesn't take this line.
  if (top && top->type == type && indent <= top->data) {
    top->data = indent;
    return;
    // There might be other cases, like if the top list is a list of different
    // types, but that's handled by BLOCK_CLOSE in `close_list_if_needed` and
    // we shouldn't see that state here.
  }

  push_block(s, type, indent);
}

static bool handle_ordered_list_marker(Scanner *s, TSLexer *lexer,
                                       const bool *valid_symbols,
                                       TokenType marker) {
  if (marker != IGNORED && valid_symbols[marker] && may_begin_item(s)) {
    ensure_list_open(s, list_marker_to_block(marker), s->advanced);
    lexer->result_symbol = marker;
    lexer->mark_end(lexer);
    return true;
  } else {
    return false;
  }
}

// Consumes until newline or eof, only allowing 'c' or whitespace.
// Returns the number of 'c' encountered (0 if any other character is
// encountered).
static uint8_t consume_line_with_char_or_whitespace(Scanner *s, TSLexer *lexer,
                                                    char c) {
  uint8_t seen = 0;
  while (!lexer->eof(lexer)) {
    if (lexer->lookahead == c) {
      ++seen;
      advance(s, lexer);
    } else if (lexer->lookahead == ' ') {
      advance(s, lexer);
    } else if (lexer->lookahead == '\r') {
      advance(s, lexer);
    } else if (lexer->lookahead == '\n') {
      return seen;
    } else {
      return 0;
    }
  }
  return seen;
}

// Either parse a list item marker (like '- ') or a thematic break
// (like '- - -').
static bool parse_list_marker_or_thematic_break(
    Scanner *s, TSLexer *lexer, const bool *valid_symbols, char marker,
    TokenType marker_type, BlockType list_type, TokenType thematic_break_type) {
  if (!valid_symbols[marker_type] && !valid_symbols[thematic_break_type] &&
      !valid_symbols[LIST_MARKER_TASK_BEGIN]) {
    return false;
  }

#ifdef DJOT_SCANNER_DEBUG
  assert(lexer->lookahead == marker);
#endif
  advance(s, lexer);

  // We should prioritize a thematic break over lists.
  // We need to remember if a '- ' is found, which means we can open a list.
  bool can_be_list_marker =
      (valid_symbols[marker_type] || valid_symbols[LIST_MARKER_TASK_BEGIN]) &&
      may_begin_item(s) && lexer->lookahead == ' ';

  // We have now checked the two first characters.
  uint32_t marker_count = lexer->lookahead == marker ? 2 : 1;

  bool can_be_thematic_break = valid_symbols[thematic_break_type] &&
                               (marker_count == 2 || lexer->lookahead == ' ');

  // We might have scanned a '- ', we need to mark the end here
  // so we can go back to simply returning a list marker that
  // only consumes these two characters.
  advance(s, lexer);
  lexer->mark_end(lexer);

  // Check a thematic break that can span the entire line.
  if (can_be_thematic_break) {
    marker_count += consume_line_with_char_or_whitespace(s, lexer, marker);
    if (marker_count >= 3) {
      lexer->result_symbol = thematic_break_type;
      lexer->mark_end(lexer);
      return true;
    }
  }

  if (can_be_list_marker) {
    if (valid_symbols[LIST_MARKER_TASK_BEGIN]) {
      if (scan_task_list_marker(s, lexer)) {
        ensure_list_open(s, LIST_TASK, 5 + consume_whitespace(s, lexer));
        lexer->result_symbol = LIST_MARKER_TASK_BEGIN;
        return true;
      }
    }

    if (valid_symbols[marker_type]) {
      ensure_list_open(s, list_type, 2);
      lexer->result_symbol = marker_type;
      return true;
    }
  }

  return false;
}

static bool scan_verbatim_to_end_no_newline(Scanner *s, TSLexer *lexer) {
  uint8_t tick_count = consume_chars(s, lexer, '`');
  if (tick_count == 0) {
    return false;
  }
  while (!lexer->eof(lexer)) {
    switch (lexer->lookahead) {
    case '\\':
      advance(s, lexer);
      advance(s, lexer);
      break;
    case '`':
      if (consume_chars(s, lexer, '`') == tick_count) {
        return true;
      }
      break;
    case '\n':
      return false;
    default:
      advance(s, lexer);
    }
  }
  return false;
}

static bool scan_ref_def(Scanner *s, TSLexer *lexer) {
  // Link label in a definition can be any inline except newlines.
  while (!lexer->eof(lexer) && lexer->lookahead != ']') {
    switch (lexer->lookahead) {
    case '\\':
      advance(s, lexer);
      advance(s, lexer);
      break;
    case '\n':
      return false;
    case '`':
      // We must have ending ticks for this to be a valid label.
      if (!scan_verbatim_to_end_no_newline(s, lexer)) {
        return false;
      }
      break;
    default:
      advance(s, lexer);
    }
  }

  if (lexer->lookahead != ']') {
    return false;
  }
  advance(s, lexer);
  if (lexer->lookahead != ':') {
    return false;
  }
  advance(s, lexer);

  // Don't actually have to have anything else after the colon.
  return true;
}

static bool parse_ref_def_begin(Scanner *s, TSLexer *lexer,
                                const bool *valid_symbols) {
  if (!valid_symbols[LINK_REF_DEF_MARK_BEGIN]) {
    return false;
  }
  if (!scan_ref_def(s, lexer)) {
    return false;
  }

  push_block(s, LINK_REF_DEF, 0);
  lexer->result_symbol = LINK_REF_DEF_MARK_BEGIN;
  return true;
}

static bool parse_link_ref_def_label_end(Scanner *s, TSLexer *lexer) {
  if (lexer->lookahead != ']') {
    return false;
  }
  Block *top = peek_block(s);
  if (!top || top->type != LINK_REF_DEF) {
    return false;
  }

  // Prevent inline from reaching outside of the link label.
  if (s->open_inline.size > 0) {
    return false;
  }

  remove_block(s);
  lexer->result_symbol = LINK_REF_DEF_LABEL_END;
  return true;
}

static bool scan_footnote_begin(Scanner *s, TSLexer *lexer) {
  if (lexer->lookahead != '^') {
    return false;
  }
  advance(s, lexer);

  // Identifier can have surrounding whitespace
  consume_whitespace(s, lexer);
  if (!scan_identifier(s, lexer)) {
    return false;
  }
  consume_whitespace(s, lexer);

  // Scan `]:`
  if (lexer->lookahead != ']') {
    return false;
  }
  advance(s, lexer);
  if (lexer->lookahead != ':') {
    return false;
  }
  advance(s, lexer);

  // Don't actually have to have anything else after the colon.
  return true;
}

static bool parse_footnote_begin(Scanner *s, TSLexer *lexer,
                                 const bool *valid_symbols) {
  if (!valid_symbols[FOOTNOTE_MARK_BEGIN] || !may_begin_item(s)) {
    return false;
  }
  if (!scan_footnote_begin(s, lexer)) {
    return false;
  }

  if (!valid_symbols[IN_FALLBACK]) {
    push_block(s, FOOTNOTE, s->indent + 1);
    uint32_t width = s->advanced;
    s->indent = add_columns(s->indent, width + consume_whitespace(s, lexer));
  }

  s->line_start = LINE_BEGINS_WITH_MARKER;
  lexer->result_symbol = FOOTNOTE_MARK_BEGIN;

  return true;
}

static bool parse_open_bracket(Scanner *s, TSLexer *lexer,
                               const bool *valid_symbols) {
  // Needs to differentiate between:
  //
  //   [^x]: footnote
  //   [yy]: link definition
  //
  // Both markers are zero-width tokens that scans the entire line for
  // validity.

  if (!valid_symbols[FOOTNOTE_MARK_BEGIN] &&
      !valid_symbols[LINK_REF_DEF_MARK_BEGIN]) {
    return false;
  }

  // Scan initial `[^`
  if (lexer->lookahead != '[') {
    return false;
  }
  advance(s, lexer);

  if (lexer->lookahead == '^') {
    return parse_footnote_begin(s, lexer, valid_symbols);
  } else {
    return parse_ref_def_begin(s, lexer, valid_symbols);
  }
}

static bool parse_dash(Scanner *s, TSLexer *lexer, const bool *valid_symbols) {
  return parse_list_marker_or_thematic_break(s, lexer, valid_symbols, '-',
                                             LIST_MARKER_DASH, LIST_DASH,
                                             THEMATIC_BREAK_DASH);
}

static bool parse_star(Scanner *s, TSLexer *lexer, const bool *valid_symbols) {
  return parse_list_marker_or_thematic_break(s, lexer, valid_symbols, '*',
                                             LIST_MARKER_STAR, LIST_STAR,
                                             THEMATIC_BREAK_STAR);
}

static bool parse_plus(Scanner *s, TSLexer *lexer, const bool *valid_symbols) {
  if (!valid_symbols[LIST_MARKER_PLUS] &&
      !valid_symbols[LIST_MARKER_TASK_BEGIN]) {
    return false;
  }
  if (!may_begin_item(s) || !scan_bullet_list_marker(s, lexer, '+')) {
    return false;
  }

  // We should only consume '+ '.
  lexer->mark_end(lexer);

  if (valid_symbols[LIST_MARKER_TASK_BEGIN]) {
    if (scan_task_list_marker(s, lexer)) {
      ensure_list_open(s, LIST_TASK, 5 + consume_whitespace(s, lexer));
      lexer->result_symbol = LIST_MARKER_TASK_BEGIN;
      return true;
    }
  }

  if (valid_symbols[LIST_MARKER_PLUS]) {
    ensure_list_open(s, LIST_PLUS, 2);
    lexer->result_symbol = LIST_MARKER_PLUS;
    return true;
  }

  return false;
}

// Do the containers around the open list at the top take the line? They are asked
// outermost first, as in `scan_paragraph_end`.
//
// The scan moves past the `> ` of each block quote whose marker comes next on
// the line, and past blank lines of a block quote. The last line's level and
// indentation are in `s` when it returns true.
static bool scan_list_prefix(Scanner *s, TSLexer *lexer) {
  for (size_t i = 0; i + 1 < s->open_blocks.size; ++i) {
    Block *b = array_get(&s->open_blocks, i);
    if (b->type == FOOTNOTE || is_list(b->type)) {
      if (!takes_indentation(s, b)) {
        return false;
      }
    } else if (b->type == BLOCK_QUOTE && b->data > s->block_quote_level) {
      bool ending_newline = false;
      if (!scan_block_quote_marker(s, lexer, &ending_newline)) {
        return false;
      }
      s->block_quote_level = b->data;
      s->indent = consume_whitespace(s, lexer);
      if (!ending_newline && lexer->lookahead == '\n') {
        advance(s, lexer);
        s->indent = consume_whitespace(s, lexer);
        ending_newline = true;
      }
      if (ending_newline) {
        // The blank line belongs to the list, so ask again about the next one.
        s->block_quote_level = 0;
        i = (size_t)-1;
      }
    }
  }
  return true;
}

static bool parse_list_item_end(Scanner *s, TSLexer *lexer,
                                const bool *valid_symbols) {
  // We only look at the top, list item end is only valid if we're
  // about to close the list. Otherwise we need to close the open blocks
  // first.
  Block *list = peek_block(s);
  if (!list || !is_list(list->type)) {
    return false;
  }

  // No open inline at block boundary.
  if (s->open_inline.size > 0) {
    return false;
  }

  // At EOF, end the list_item regardless of indent so we can accept open lists.
  if (lexer->eof(lexer)) {
    lexer->result_symbol = LIST_ITEM_END;
    s->blocks_to_close = 1;
    return true;
  }

  // We're still inside the list, don't end it yet.
  if (takes_indentation(s, list)) {
    return false;
  }

  // Scanning the block prefix markers are necessary so we can
  // tell if we should end a list item or not.
  // For example in a list like this:
  //
  //   > - a
  //   > - b
  //
  // If we should end the `a` list item we need to be able to scan `- b`
  // later in this function.
  // But first we need to skip the `> ` tokens. If the containers around the
  // list don't take the line, the list ends.
  uint8_t level = s->block_quote_level;
  uint8_t indent = s->indent;
  if (!scan_list_prefix(s, lexer)) {
    lexer->result_symbol = LIST_ITEM_END;
    s->block_quote_level = level;
    s->indent = indent;
    s->blocks_to_close = 1;
    return true;
  }

  // Check indent again after we've parsed the block quote markers.
  // This to allow indented paragraphs inside lists:
  //
  //   > - a
  //   >
  //   >   text
  //
  // We're not ending the list then, and output a block quote prefix.
  if (s->block_quote_level > level && s->indent >= list->data &&
      valid_symbols[BLOCK_QUOTE_CONTINUATION]) {
    lexer->mark_end(lexer);
    lexer->result_symbol = BLOCK_QUOTE_CONTINUATION;
    return true;
  }
  s->block_quote_level = level;
  s->indent = indent;

  // Handle the special case of a list item following this. In the container around
  // the list, an item of the same type continues the list at any indentation:
  //
  //      - a
  //
  //    - b
  //
  // One of another type closes the entire list.
  TokenType next_marker = scan_next_item_marker(s, lexer);
  if (next_marker != IGNORED) {
    bool different_type = list_marker_to_block(next_marker) != list->type;

    // If we're continuing the list we shouldn't emit a BLOCK_CLOSE.
    if (different_type) {
      s->blocks_to_close = 1;
    }
    lexer->result_symbol = LIST_ITEM_END;
    return true;
  }

  lexer->result_symbol = LIST_ITEM_END;
  s->blocks_to_close = 1;
  return true;
}

// `after_marker` should be true right after a marker of the same line, where a
// fence can't close the div around the item: that div sees the marker first.
static bool parse_colon(Scanner *s, TSLexer *lexer, const bool *valid_symbols,
                        bool after_marker) {
  bool can_be_div = valid_symbols[DIV_OPENER_CHECK] ||
                    valid_symbols[DIV_BEGIN] || valid_symbols[DIV_END] ||
                    valid_symbols[BLOCK_CLOSE];
  if (!valid_symbols[LIST_MARKER_DEFINITION] && !can_be_div) {
    return false;
  }
#ifdef DJOT_SCANNER_DEBUG
  assert(lexer->lookahead == ':');
#endif
  advance(s, lexer);

  if (lexer->lookahead == ' ') {
    // Found a `: `, can only be a list.
    if (valid_symbols[LIST_MARKER_DEFINITION] && may_begin_item(s)) {
      ensure_list_open(s, LIST_DEFINITION, 2);
      lexer->result_symbol = LIST_MARKER_DEFINITION;
      lexer->mark_end(lexer);
      return true;
    } else {
      // Can't be a div anymore.
      return false;
    }
  }

  if (!can_be_div) {
    return false;
  }

  // We consumed a colon in the start of the function.
  uint8_t colons = consume_chars(s, lexer, ':') + 1;
  if (colons < 3) {
    return false;
  }

  size_t from_top = closed_div_from_top(s, colons);

  // Zero-width gate for an opener (top-level, or a nested fence with a class);
  // emitting it kills the close branch so a classed `:::` nests.
  if (valid_symbols[DIV_OPENER_CHECK]) {
    bool is_opener = from_top == 0 || after_marker;
    if (!is_opener && s->open_inline.size == 0 &&
        (lexer->lookahead == ' ' || lexer->lookahead == '\t')) {
      while (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
        advance(s, lexer);
      }
      is_opener = lexer->lookahead != '\n' && lexer->lookahead != '\r' &&
                  !lexer->eof(lexer);
    }
    if (is_opener) {
      lexer->result_symbol = DIV_OPENER_CHECK;
      return true;
    }
  }

  if (valid_symbols[DIV_BEGIN]) {
    push_block(s, DIV, colons);
    lexer->mark_end(lexer);
    lexer->result_symbol = DIV_BEGIN;
    return true;
  }

  // A fence with no matching open div never closes (it was an opener above).
  if (from_top == 0) {
    return false;
  }

  // Don't let inline escape block boundary.
  if (s->open_inline.size > 0) {
    return false;
  }

  if (valid_symbols[DIV_END]) {
    remove_block(s);
    // Absorb trailing whitespace so `:::  ` still closes.
    consume_whitespace(s, lexer);
    lexer->mark_end(lexer);
    lexer->result_symbol = DIV_END;
    return true;
  }
  if (valid_symbols[BLOCK_CLOSE]) {
    s->blocks_to_close = from_top - 1;
    lexer->result_symbol = BLOCK_CLOSE;
    return true;
  }
  return false;
}

static bool parse_heading(Scanner *s, TSLexer *lexer,
                          const bool *valid_symbols) {
  // Note that headings don't contain other blocks, only inline.
  Block *top = peek_block(s);

  // Avoids consuming `#` inside code/verbatim contexts.
  if ((top && top->type == CODE_BLOCK)) {
    return false;
  }

  bool top_heading = top && top->type == HEADING;

  uint8_t hash_count = consume_chars(s, lexer, '#');

  // We found a `# ` that can start or continue a heading.
  if (hash_count > 0 && lexer->lookahead == ' ') {
    if (!valid_symbols[HEADING_BEGIN] && !valid_symbols[HEADING_CONTINUATION] &&
        !valid_symbols[BLOCK_CLOSE]) {
      return false;
    }

    advance(s, lexer); // Consume the ' '.

    if (valid_symbols[HEADING_CONTINUATION] && top_heading &&
        top->data == hash_count) {
      // We're in a heading matching the same number of '#'.
      lexer->mark_end(lexer);
      lexer->result_symbol = HEADING_CONTINUATION;
      return true;
    }

    if (valid_symbols[BLOCK_CLOSE] && top_heading && top->data != hash_count &&
        s->open_inline.size == 0) {
      // Found a mismatched heading level, need to close the previous
      // before opening this one.
      lexer->result_symbol = BLOCK_CLOSE;
      remove_block(s);
      return true;
    }

    // Open a new heading.
    if (valid_symbols[HEADING_BEGIN]) {
      // Sections are created on the root level (or nested inside other
      // sections). They should be closed when a header with the same or fewer
      // `#` is encountered, and then a new section should be started.
      if (!top || (top->type == SECTION && top->data < hash_count)) {
        push_block(s, SECTION, hash_count);
      } else if (top && top->type == SECTION && top->data >= hash_count) {
        // NOTE closing multiple nested sections requires us to re-scan the
        // heading when we return without saving our work.
        lexer->result_symbol = BLOCK_CLOSE;
        remove_block(s);
        return true;
      }

      push_block(s, HEADING, hash_count);
      lexer->mark_end(lexer);
      lexer->result_symbol = HEADING_BEGIN;
      return true;
    }
  } else if (top_heading) {
    // We didn't find any marker, but we might be able to continue
    // the heading lazily. A `#` without a space after it is text.

    // We need to always provide a BLOCK_CLOSE to end headings.
    // We do this here, either when a blankline is followed or
    // by the end of a container block.
    if (valid_symbols[BLOCK_CLOSE] && hash_count == 0 &&
        (scan_eof_or_blankline(s, lexer) ||
         scan_containing_block_closing_marker(s, lexer))) {
      remove_block(s);
      lexer->result_symbol = BLOCK_CLOSE;
      return true;
    }

    // We should continue the heading, if it's open.
    if (valid_symbols[HEADING_CONTINUATION]) {
      lexer->result_symbol = HEADING_CONTINUATION;
      return true;
    }
  }

  return false;
}

static bool parse_footnote_end(Scanner *s, TSLexer *lexer) {
  Block *top = peek_block(s);
  if (!top || top->type != FOOTNOTE) {
    return false;
  }

  if (takes_indentation(s, top) && !lexer->eof(lexer)) {
    return false;
  }

  // Don't let inline escape boundary.
  if (s->open_inline.size > 0) {
    return false;
  }

  remove_block(s);
  lexer->result_symbol = FOOTNOTE_END;
  return true;
}

static bool parse_footnote_continuation(Scanner *s, TSLexer *lexer) {
  Block *footnote = peek_block(s);
  if (!footnote || footnote->type != FOOTNOTE) {
    return false;
  }

  if (!takes_indentation(s, footnote) || lexer->eof(lexer)) {
    return false;
  }

  lexer->mark_end(lexer);
  lexer->result_symbol = FOOTNOTE_CONTINUATION;
  return true;
}

// Scan from a `|` to the next `|`, respecting verbatim and escapes.
// May not contain any newline.
//
// Sets `row_end` if nothing but whitespace is left on the line, as after the
// last `|` of a row.
static bool scan_table_cell(Scanner *s, TSLexer *lexer, bool *separator,
                            bool *row_end) {
  consume_whitespace(s, lexer);

  *row_end = lexer->lookahead == '\n' || lexer->eof(lexer);
  *separator = true;

  bool first_char = true;
  while (!lexer->eof(lexer)) {
    switch (lexer->lookahead) {
    case '\\':
      *separator = false;
      advance(s, lexer);
      advance(s, lexer);
      break;
    case '\n':
      return false;
    case '`':
      *separator = false;
      // We must have ending ticks for this to be a valid table cell.
      if (!scan_verbatim_to_end_no_newline(s, lexer)) {
        return false;
      }
      break;

    case '|':
      return true;
    case ':':
      advance(s, lexer);

      consume_whitespace(s, lexer);
      // A `:` can begin or end a separator cell.
      if (lexer->lookahead == '|') {
        return true;
      } else if (!first_char) {
        *separator = false;
      }
      break;
    case '-':
      advance(s, lexer);
      break;
    default:
      *separator = false;
      advance(s, lexer);
      break;
    }

    first_char = false;
  }
  return false;
}

static bool scan_separator_row(Scanner *s, TSLexer *lexer) {
  uint8_t cell_count = 0;
  bool curr_separator;
  bool row_end;
  while (scan_table_cell(s, lexer, &curr_separator, &row_end)) {
    if (!curr_separator) {
      return false;
    }
    ++cell_count;
    if (lexer->lookahead == '|') {
      advance(s, lexer);
    }
  }

  // Nothing but whitespace and then a newline, or the end of the file, may
  // follow a table row.
  return cell_count > 0 && row_end;
}

static bool scan_table_row(Scanner *s, TSLexer *lexer, TokenType *row_type) {
  if (s->state & STATE_TABLE_SEPARATOR_NEXT) {
    s->state &= ~STATE_TABLE_SEPARATOR_NEXT;
    *row_type = TABLE_SEPARATOR_BEGIN;
    return true;
  }

  uint8_t cell_count = 0;
  bool all_separators = true;
  bool curr_separator;
  bool row_end;
  while (scan_table_cell(s, lexer, &curr_separator, &row_end)) {
    if (!curr_separator) {
      all_separators = false;
    }
    ++cell_count;
    if (lexer->lookahead == '|') {
      advance(s, lexer);
    }
  }

  // Nothing but whitespace and then a newline, or the end of the file, may
  // follow a table row.
  if (cell_count == 0 || !row_end) {
    return false;
  }
  if (lexer->eof(lexer)) {
    // The last row of a file that doesn't end with a newline. No row follows
    // it, so it can't be a header.
    *row_type = all_separators ? TABLE_SEPARATOR_BEGIN : TABLE_ROW_BEGIN;
    return true;
  }

  // Consume newline.
  advance(s, lexer);
  if (all_separators) {
    *row_type = TABLE_SEPARATOR_BEGIN;
  } else {
    // We need to check the next row and if that is full of separators then
    // this is a header, otherwise it's a regular row.
    // We also need to check for any block quote markers on that row.
    bool newline = false;
    scan_block_quote_markers(s, lexer, &newline);

    if (!newline && scan_separator_row(s, lexer)) {
      s->state |= STATE_TABLE_SEPARATOR_NEXT;
      *row_type = TABLE_HEADER_BEGIN;
    } else {
      *row_type = TABLE_ROW_BEGIN;
    }
  }
  return true;
}

static bool check_inline_whitespace(TSLexer *lexer) {
  switch (lexer->lookahead) {
  case ' ':
  case '\t':
  case '\r':
    return true;
  default:
    return false;
  }
}

static bool parse_table_begin(Scanner *s, TSLexer *lexer,
                              const bool *valid_symbols) {
  if (lexer->lookahead != '|') {
    return false;
  }
  if (!valid_symbols[TABLE_ROW_BEGIN] &&
      !valid_symbols[TABLE_SEPARATOR_BEGIN] &&
      !valid_symbols[TABLE_HEADER_BEGIN]) {
    return false;
  }

  // The tokens should consume the pipe.
  advance(s, lexer);
  lexer->mark_end(lexer);

  TokenType row_type;
  if (!scan_table_row(s, lexer, &row_type)) {
    return false;
  }

  push_block(s, TABLE_ROW, 0);
  lexer->result_symbol = row_type;
  return true;
}

// Ends a table row at its newline, or at the end of a file that doesn't end
// with a newline. Spaces after the row's last `|` are a part of the token.
static bool parse_table_end_newline(Scanner *s, TSLexer *lexer) {
  consume_whitespace(s, lexer);
  if (lexer->lookahead != '\n' && !lexer->eof(lexer)) {
    return false;
  }
  Block *top = peek_block(s);
  if (!top || top->type != TABLE_ROW) {
    return false;
  }

  remove_block(s);
  if (lexer->lookahead == '\n') {
    advance(s, lexer);
    s->block_quote_level = 0;
    begin_line(s, line_start_next(lexer));
  }
  lexer->result_symbol = TABLE_ROW_END_NEWLINE;
  lexer->mark_end(lexer);
  return true;
}

static bool parse_table_cell_end(Scanner *s, TSLexer *lexer) {
  if (lexer->lookahead != '|') {
    return false;
  }
  // Can only close a cell (or row) if all inline spans have been closed.
  if (s->open_inline.size > 0) {
    return false;
  }

  Block *top = peek_block(s);
  if (!top || top->type != TABLE_ROW) {
    return false;
  }

  --top->data;
  advance(s, lexer); // Consumes the `|`
  lexer->result_symbol = TABLE_CELL_END;
  lexer->mark_end(lexer);
  return true;
}

static bool parse_table_caption_begin(Scanner *s, TSLexer *lexer) {
  if (lexer->lookahead != '^') {
    return false;
  }

  advance(s, lexer);
  if (lexer->lookahead != ' ') {
    return false;
  }
  advance(s, lexer);
  push_block(s, TABLE_CAPTION, add_columns(s->indent, 2));
  lexer->mark_end(lexer);
  lexer->result_symbol = TABLE_CAPTION_BEGIN;
  return true;
}

static bool parse_table_caption_end(Scanner *s, TSLexer *lexer) {
  Block *caption = peek_block(s);
  if (!caption || caption->type != TABLE_CAPTION) {
    return false;
  }
  // Don't let inline escape caption.
  if (s->open_inline.size > 0) {
    return false;
  }

  // End is only checked at the beginning of a line, and should stop if we're
  // not indented enough.
  if (s->indent >= caption->data) {
    return false;
  }

  remove_block(s);
  lexer->result_symbol = TABLE_CAPTION_END;
  return true;
}

// Scan until the end of a comment, either consuming the next `%`
// or before the ending `}`.
static bool scan_comment(Scanner *s, TSLexer *lexer, uint8_t indent,
                         bool *must_be_inline_comment) {
  if (lexer->lookahead != '%') {
    return false;
  }
  advance(s, lexer);

  while (!lexer->eof(lexer)) {
    switch (lexer->lookahead) {
    case '%':
      advance(s, lexer);
      return true;
    case '}':
      return true;
    case '\\':
      advance(s, lexer);
      break;
    case '\n':
      advance(s, lexer);
      // Need to match indent for comments inside attributes
      // but not for inline comments.
      if (indent != consume_whitespace(s, lexer)) {
        *must_be_inline_comment = true;
      }
      // Can only have one newline in a row for a valid attribute.
      if (lexer->lookahead == '\n') {
        return false;
      }
      break;
    }
    advance(s, lexer);
  }
  return false;
}

static bool scan_value(Scanner *s, TSLexer *lexer) {
  if (lexer->lookahead == '"') {
    // First "
    advance(s, lexer);
    if (!scan_until_unescaped(s, lexer, '"')) {
      return false;
    }
    // Last "
    advance(s, lexer);
    return true;
  } else {
    return scan_identifier(s, lexer);
  }
}

// Scan an attribute or a comment from after its `{` up to its `}`, which isn't
// consumed. A later line of a block attribute has the indentation `indent`.
static bool scan_attribute(Scanner *s, TSLexer *lexer, uint8_t indent,
                           bool *can_be_inline_comment,
                           bool *must_be_inline_comment) {
  // An inline comment must follow the `{% ... %}` format.
  *can_be_inline_comment = lexer->lookahead == '%';
  *must_be_inline_comment = false;

  while (!lexer->eof(lexer)) {
    uint8_t space = consume_whitespace(s, lexer);
    if (space > 0) {
      *can_be_inline_comment = false;
    }

    switch (lexer->lookahead) {
    case '\\':
      *can_be_inline_comment = false;
      advance(s, lexer);
      advance(s, lexer);
      break;
    case '}':
      return true;
    case '.':
      *can_be_inline_comment = false;
      advance(s, lexer);
      if (!scan_identifier(s, lexer)) {
        return false;
      }
      break;
    case '#':
      *can_be_inline_comment = false;
      advance(s, lexer);
      if (!scan_identifier(s, lexer)) {
        return false;
      }
      break;
    case '%':
      if (!scan_comment(s, lexer, indent, must_be_inline_comment)) {
        return false;
      }
      break;
    case '\n':
      *can_be_inline_comment = false;
      advance(s, lexer);
      // Need to match indent!
      if (indent != consume_whitespace(s, lexer)) {
        return false;
      }
      // Can only have one newline in a row for a valid attribute.
      if (lexer->lookahead == '\n') {
        return false;
      }
      break;
    default:
      *can_be_inline_comment = false;
      // First scan a key
      if (!scan_identifier(s, lexer)) {
        return false;
      }
      // Must have equals
      if (lexer->lookahead != '=') {
        return false;
      }
      advance(s, lexer);
      // Then scan the value
      if (!scan_value(s, lexer)) {
        return false;
      }
    }
  }
  return false;
}

static bool parse_open_curly_bracket(Scanner *s, TSLexer *lexer,
                                     const bool *valid_symbols) {

  if (!valid_symbols[BLOCK_ATTRIBUTE_BEGIN] &&
      !valid_symbols[INLINE_COMMENT_BEGIN]) {
    return false;
  }
  if (lexer->lookahead != '{') {
    return false;
  }
  // The token may not take in a mark that a scan above has skipped without a
  // match, as in `a #{% b %}`: the `{` belongs to that mark then.
  if (s->advanced > 0) {
    return false;
  }
  // Only consume the `{`, if successful.
  advance(s, lexer);
  lexer->mark_end(lexer);

  // Match indent to one past the `{`
  uint8_t indent = add_columns(s->indent, 1);

  bool can_be_inline_comment;
  bool must_be_inline_comment;
  if (!scan_attribute(s, lexer, indent, &can_be_inline_comment,
                      &must_be_inline_comment)) {
    return false;
  }
  if (can_be_inline_comment && valid_symbols[INLINE_COMMENT_BEGIN]) {
    lexer->result_symbol = INLINE_COMMENT_BEGIN;
    return true;
  }
  if (!must_be_inline_comment && valid_symbols[BLOCK_ATTRIBUTE_BEGIN]) {
    lexer->result_symbol = BLOCK_ATTRIBUTE_BEGIN;
    return true;
  }
  return false;
}

static bool parse_hard_line_break(Scanner *s, TSLexer *lexer) {
  if (lexer->lookahead != '\\') {
    return false;
  }
  advance(s, lexer);
  lexer->mark_end(lexer);
  if (lexer->lookahead != '\n') {
    return false;
  }
  lexer->result_symbol = HARD_LINE_BREAK;
  return true;
}

// Is nothing but whitespace left on the line?
static bool scan_rest_is_blank(Scanner *s, TSLexer *lexer) {
  consume_whitespace(s, lexer);
  return lexer->lookahead == '\n' || lexer->eof(lexer);
}

// Scan the first characters of a line, after its indentation, for the block
// that the line would begin by itself. Each marker is one that the scans which
// begin the blocks accept, and a line with none of them is a paragraph.
//
// `closing_colons` is the number of colons of a fence that may close a div, and
// 0 for every other line. The scan also skips the space after a `>`.
static BlockStart scan_block_start(Scanner *s, TSLexer *lexer, uint8_t indent,
                                   uint8_t *closing_colons) {
  *closing_colons = 0;
  if (lexer->lookahead == '\n' || lexer->eof(lexer)) {
    return START_BLANK;
  }

  bool found = false;
  switch (lexer->lookahead) {
  case '>':
    advance(s, lexer);
    if (lexer->lookahead == ' ') {
      advance(s, lexer);
      return START_BLOCK_QUOTE;
    }
    return lexer->lookahead == '\n' ? START_BLOCK_QUOTE : START_PARAGRAPH;
  case '#':
    consume_chars(s, lexer, '#');
    found = lexer->lookahead == ' ';
    break;
  case ':': {
    uint8_t colons = consume_chars(s, lexer, ':');
    if (colons == 1) {
      // The marker of a definition list.
      found = lexer->lookahead == ' ';
      break;
    }
    if (colons < 3) {
      return START_PARAGRAPH;
    }
    if (scan_rest_is_blank(s, lexer)) {
      *closing_colons = colons;
      return START_OTHER;
    }
    // Only the name of a class may follow the colons.
    found = scan_identifier(s, lexer) && scan_rest_is_blank(s, lexer);
    break;
  }
  case '`':
    if (consume_chars(s, lexer, '`') < 3) {
      return START_PARAGRAPH;
    }
    // Only the name of a language may follow the ticks.
    consume_whitespace(s, lexer);
    while (!is_whitespace_or_end_next(lexer) && lexer->lookahead != '`') {
      advance(s, lexer);
    }
    found = scan_rest_is_blank(s, lexer);
    break;
  case '-':
  case '*': {
    // The marker of a list, or a thematic break.
    char marker = lexer->lookahead;
    advance(s, lexer);
    found = lexer->lookahead == ' ' ||
            consume_line_with_char_or_whitespace(s, lexer, marker) >= 2;
    break;
  }
  case '+':
    advance(s, lexer);
    found = lexer->lookahead == ' ';
    break;
  case '|': {
    advance(s, lexer);
    bool separator;
    bool row_end;
    uint8_t cells = 0;
    while (scan_table_cell(s, lexer, &separator, &row_end)) {
      advance(s, lexer);
      ++cells;
    }
    found = cells > 0 && row_end;
    break;
  }
  case '[':
    advance(s, lexer);
    found = lexer->lookahead == '^' ? scan_footnote_begin(s, lexer)
                                    : scan_ref_def(s, lexer);
    break;
  case '{': {
    // Text may follow a block attribute, but such a line is a paragraph.
    advance(s, lexer);
    bool can_be_inline_comment;
    bool must_be_inline_comment;
    if (scan_attribute(s, lexer, indent + 1, &can_be_inline_comment,
                       &must_be_inline_comment) &&
        !must_be_inline_comment) {
      advance(s, lexer);
      found = scan_rest_is_blank(s, lexer);
    }
    break;
  }
  default:
    found = scan_ordered_list_marker_token(s, lexer) != IGNORED;
    break;
  }
  return found ? START_OTHER : START_PARAGRAPH;
}

static bool is_container(BlockType type) {
  return type == BLOCK_QUOTE || type == DIV || type == FOOTNOTE ||
         is_list(type);
}

// Does the next line end the paragraph before it? The lexer is after the line's
// indentation, which is `indent`.
//
// In Djot no other block interrupts a paragraph. A line ends it only if the
// line is blank, or if a container around the paragraph doesn't take the line.
// The containers are asked outermost first, and each one passes the rest of the
// line inward:
//
// - A block quote takes a line with a `>`, and strips the marker.
// - A list item or a footnote takes a line with more indentation than its
//   marker.
// - A div takes every line but the fence that closes it.
// - Each of them also takes a line without all that, if the line would by
//   itself be a paragraph. This is Djot's lazy continuation.
//
// `at_block_start` is true where there is no paragraph yet, as after the marker
// of a list item whose first line is empty. The next line then begins the
// paragraph, so it has to be one by itself.
static bool scan_paragraph_end(Scanner *s, TSLexer *lexer, uint8_t indent,
                               bool at_block_start) {
  size_t i = 0;
  while (i < s->open_blocks.size &&
         !is_container(array_get(&s->open_blocks, i)->type)) {
    ++i;
  }
  if (i == s->open_blocks.size) {
    return lexer->lookahead == '\n' || lexer->eof(lexer);
  }

  uint8_t closing_colons;
  BlockStart start = scan_block_start(s, lexer, indent, &closing_colons);
  for (; i < s->open_blocks.size && start != START_PARAGRAPH; ++i) {
    Block *b = array_get(&s->open_blocks, i);
    if (start == START_BLANK) {
      return true;
    }
    if (b->type == BLOCK_QUOTE) {
      if (start != START_BLOCK_QUOTE) {
        return true;
      }
      indent = consume_whitespace(s, lexer);
      start = scan_block_start(s, lexer, indent, &closing_colons);
    } else if (b->type == DIV) {
      if (closing_colons >= b->data) {
        return true;
      }
    } else if (is_list(b->type) || b->type == FOOTNOTE) {
      if (indent < b->data) {
        return true;
      }
    }
  }
  return start == START_BLANK ||
         (at_block_start && start != START_PARAGRAPH);
}

static bool parse_close_paragraph(Scanner *s, TSLexer *lexer) {
  // No open inline at paragraph boundary.
  if (s->open_inline.size > 0) {
    return false;
  }
  if (!scan_paragraph_end(s, lexer, s->indent, false)) {
    return false;
  }

  lexer->result_symbol = CLOSE_PARAGRAPH;
  return true;
}

// Decide if we should emit a `NEWLINE_INLINE` token.
//
// This should only be allowed inside a paragraph (or inline context),
// not at the end of a paragraph. Therefore there's logic
// here to detect the end of a paragraph.
//
// `at_block_start` should be true if a block may begin at the newline, see
// `scan_paragraph_end`.
//
// We should have already advanced over `\n` before calling this function.
static bool emit_newline_inline(Scanner *s, TSLexer *lexer, bool blankline,
                                bool at_block_start) {
  // Need a proper `NEWLINE` to end a paragraph.
  if (lexer->eof(lexer)) {
    return false;
  }

  // Is never valid for a blank line, which may contain whitespace.
  if (blankline) {
    return false;
  }

  Block *top = peek_block(s);
  if (disallow_newline(top)) {
    return false;
  }

  // Disallow `NEWLINE_INLINE` inside headings as it uses lines of inline
  // with heading continuations instead.
  if (top && top->type == HEADING) {
    return false;
  }

  // This is a lookahead for the next line, to check if
  // there's a blankline ending the paragraph or not (in which case we
  // shouldn't emit a `NEWLINE_INLINE`).
  uint8_t next_line_whitespace = consume_whitespace(s, lexer);
  if (lexer->lookahead == '\n') {
    return false;
  }

  // Need an extra check so we don't emit a NEWLINE_INLINE at the end
  // of a table caption if there's a mismatched indent.
  if (top && top->type == TABLE_CAPTION && next_line_whitespace < top->data) {
    return false;
  }

  // Paragraph should end, don't continue.
  if (scan_paragraph_end(s, lexer, next_line_whitespace, at_block_start)) {
    return false;
  }

  lexer->result_symbol = NEWLINE_INLINE;
  return true;
}

// `blankline` should be true if the newline ends a line
// with nothing but whitespace.
static bool parse_newline(Scanner *s, TSLexer *lexer, const bool *valid_symbols,
                          bool blankline) {
  if (valid_symbols[TABLE_ROW_END_NEWLINE] &&
      parse_table_end_newline(s, lexer)) {
    return true;
  }
  if (valid_symbols[VERBATIM_END] && try_implicit_close_verbatim(s, lexer)) {
    return true;
  }

  // Various different newline types share the `\n` consumption.
  if (!valid_symbols[NEWLINE] && !valid_symbols[NEWLINE_INLINE] &&
      !valid_symbols[EOF_OR_NEWLINE]) {
    return false;
  }

  Block *top = peek_block(s);
  if (disallow_newline(top)) {
    return false;
  }

  if (lexer->lookahead == '\n') {
    advance(s, lexer);
  }
  lexer->mark_end(lexer);
  LineStart line_start = line_start_next(lexer);

  // Prefer NEWLINE_INLINE for newlines in inline context.
  // When they're no longer accepted, this marks the end of a paragraph
  // and a regular NEWLINE (or EOF_OR_NEWLINE) can be emitted.
  if (valid_symbols[NEWLINE_INLINE] &&
      emit_newline_inline(s, lexer, blankline,
                          valid_symbols[BLOCK_QUOTE_BEGIN])) {
    begin_line(s, line_start);
    lexer->result_symbol = NEWLINE_INLINE;
    return true;
  }

  // Only allow `NEWLINE_INLINE` style of newlines with open inline elements.
  if (s->open_inline.size > 0) {
    return false;
  }

  // We need to handle NEWLINE in the external scanner for our
  // changes to the Scanner state to be saved
  // (the reset of `block_quote_level` at newline in the main scan function).
  if (valid_symbols[NEWLINE]) {
    begin_line(s, line_start);
    lexer->result_symbol = NEWLINE;
    return true;
  }

  if (valid_symbols[EOF_OR_NEWLINE]) {
    begin_line(s, line_start);
    lexer->result_symbol = EOF_OR_NEWLINE;
    return true;
  }

  // Something should already have matched, but lets not rely on that shall
  // we?
  return false;
}

// Terminates a block attribute after its closing `}`.
static bool parse_block_attribute_end(Scanner *s, TSLexer *lexer) {
  uint32_t column = lexer->get_column(lexer);
  consume_whitespace(s, lexer);
  if (lexer->lookahead == '\n') {
    advance(s, lexer);
    lexer->mark_end(lexer);
    s->block_quote_level = 0;
    begin_line(s, line_start_next(lexer));
  } else if (lexer->eof(lexer)) {
    lexer->mark_end(lexer);
  } else {
    // Keep the mid-line column as indent so trailing content isn't seen as a
    // dedent that closes the list/quote.
    s->indent = column;
    s->state |= STATE_BLOCK_ATTRIBUTE_TRAILING;
  }
  lexer->result_symbol = BLOCK_ATTRIBUTE_END;
  return true;
}

// Zero-width bridge attaching a block attribute's trailing same-line content to
// an open block quote (gated before a required element, so it can't loop).
static bool parse_block_attribute_quote_continuation(Scanner *s, TSLexer *lexer,
                                                     bool at_line_start) {
  if (!(s->state & STATE_BLOCK_ATTRIBUTE_TRAILING)) {
    return false;
  }
  if (at_line_start || lexer->eof(lexer) || lexer->lookahead == '\n' ||
      lexer->lookahead == '>') {
    return false;
  }
  if (!find_block(s, BLOCK_QUOTE)) {
    return false;
  }
  s->state &= ~STATE_BLOCK_ATTRIBUTE_TRAILING;
  lexer->result_symbol = BLOCK_ATTRIBUTE_QUOTE_CONTINUATION;
  return true;
}

static bool parse_comment_newline(Scanner *s, TSLexer *lexer) {
  advance(s, lexer);
  lexer->mark_end(lexer);
  begin_line(s, line_start_next(lexer));
  lexer->result_symbol = COMMENT_NEWLINE;
  return true;
}

static bool parse_comment_end(Scanner *s, TSLexer *lexer,
                              const bool *valid_symbols) {
  if (valid_symbols[COMMENT_END_MARKER] && lexer->lookahead == '%') {
    advance(s, lexer);
    lexer->mark_end(lexer);
    lexer->result_symbol = COMMENT_END_MARKER;
    return true;
  }
  if (valid_symbols[COMMENT_CLOSE] && lexer->lookahead == '}') {
    lexer->result_symbol = COMMENT_CLOSE;
    return true;
  }
  return false;
}

static SpanType inline_span_type(InlineType type) {
  switch (type) {
  case EMPHASIS:
  case STRONG:
  case SUPERSCRIPT:
  case SUBSCRIPT:
    return SpanBracketedAndSingleNoWhitespace;
  case EMPHASIS_BRACKETED:
  case STRONG_BRACKETED:
  case HIGHLIGHTED:
  case INSERT:
  case DELETE:
    return SpanBracketed;
  case PARENS_SPAN:
  case CURLY_BRACKET_SPAN:
  case SQUARE_BRACKET_SPAN:
    return SpanSingle;
  default:
    return SpanSingle;
  }
}

static char inline_begin_token(InlineType type) {
  switch (type) {
  case VERBATIM:
    return VERBATIM_BEGIN;
  case EMPHASIS:
  case EMPHASIS_BRACKETED:
    return EMPHASIS_MARK_BEGIN;
  case STRONG:
  case STRONG_BRACKETED:
    return STRONG_MARK_BEGIN;
  case SUPERSCRIPT:
    return SUPERSCRIPT_MARK_BEGIN;
  case SUBSCRIPT:
    return SUBSCRIPT_MARK_BEGIN;
  case HIGHLIGHTED:
    return HIGHLIGHTED_MARK_BEGIN;
  case INSERT:
    return INSERT_MARK_BEGIN;
  case DELETE:
    return DELETE_MARK_BEGIN;
  case PARENS_SPAN:
    return PARENS_SPAN_MARK_BEGIN;
  case CURLY_BRACKET_SPAN:
    return CURLY_BRACKET_SPAN_MARK_BEGIN;
  case SQUARE_BRACKET_SPAN:
    return SQUARE_BRACKET_SPAN_MARK_BEGIN;
  default:
    return ERROR;
  }
}

static char inline_end_token(InlineType type) {
  switch (type) {
  case VERBATIM:
    return VERBATIM_END;
  case EMPHASIS:
  case EMPHASIS_BRACKETED:
    return EMPHASIS_END;
  case STRONG:
  case STRONG_BRACKETED:
    return STRONG_END;
  case SUPERSCRIPT:
    return SUPERSCRIPT_END;
  case SUBSCRIPT:
    return SUBSCRIPT_END;
  case HIGHLIGHTED:
    return HIGHLIGHTED_END;
  case INSERT:
    return INSERT_END;
  case DELETE:
    return DELETE_END;
  case PARENS_SPAN:
    return PARENS_SPAN_END;
  case CURLY_BRACKET_SPAN:
    return CURLY_BRACKET_SPAN_END;
  case SQUARE_BRACKET_SPAN:
    return SQUARE_BRACKET_SPAN_END;
  default:
    return ERROR;
  }
}

static char inline_marker(InlineType type) {
  switch (type) {
  case EMPHASIS:
  case EMPHASIS_BRACKETED:
    return '_';
  case STRONG:
  case STRONG_BRACKETED:
    return '*';
  case SUPERSCRIPT:
    return '^';
  case SUBSCRIPT:
    return '~';
  case HIGHLIGHTED:
    return '=';
  case INSERT:
    return '+';
  case DELETE:
    return '-';
  case PARENS_SPAN:
    return ')';
  case CURLY_BRACKET_SPAN:
    return '}';
  case SQUARE_BRACKET_SPAN:
    return ']';
  default:
    // Not used as verbatim is parsed separately.
    return '`';
  }
}

// Collapses split variants so callers that match either open form find both.
static InlineType inline_type_family(InlineType type) {
  if (type == EMPHASIS_BRACKETED) {
    return EMPHASIS;
  }
  if (type == STRONG_BRACKETED) {
    return STRONG;
  }
  return type;
}

// True for the single-form openers — the two types whose grammar wires up
// `_non_whitespace_check`. Not for the `_BRACKETED` variants.
static bool is_single_emphasis_or_strong(InlineType type) {
  return type == EMPHASIS || type == STRONG;
}

static Inline *find_inline(Scanner *s, InlineType type) {
  for (int i = s->open_inline.size - 1; i >= 0; --i) {
    Inline *e = array_get(&s->open_inline, i);
    if (inline_type_family(e->type) == type) {
      return e;
    }
  }
  return NULL;
}

static bool scan_single_span_end(Scanner *s, TSLexer *lexer, char marker) {
  if (lexer->lookahead != marker) {
    return false;
  }
  advance(s, lexer);
  return true;
}

// Match a `_}` style token.
static bool scan_bracketed_span_end(Scanner *s, TSLexer *lexer, char marker) {
  if (lexer->lookahead != marker) {
    return false;
  }
  advance(s, lexer);
  if (lexer->lookahead != '}') {
    return false;
  }
  advance(s, lexer);
  return true;
}

// Scan an ending token for a span (`_` or `_}`) if marker == '_'.
//
// This routine is responsible for parsing the trailing whitespace in a span,
// so the token may become a `  _}`.
//
// If `whitespace_sensitive == true` then we should not allow a space
// before the single marker (` _` isn't a valid ending token)
// and only allow spaces with the bracketed variant.
static bool scan_span_end(Scanner *s, TSLexer *lexer, char marker,
                          bool whitespace_sensitive) {
  // Match `_` or `_}`
  if (lexer->lookahead == marker) {
    advance(s, lexer);
    if (lexer->lookahead == '}') {
      advance(s, lexer);
    }
    return true;
  }

  if (whitespace_sensitive && consume_whitespace(s, lexer) == 0) {
    return false;
  }

  // Only match `_}`.
  return scan_bracketed_span_end(s, lexer, marker);
}

static bool scan_span_end_marker(Scanner *s, TSLexer *lexer,
                                 InlineType element) {
  char marker = inline_marker(element);

  switch (inline_span_type(element)) {
  case SpanSingle:
    return scan_single_span_end(s, lexer, marker);
  case SpanBracketed:
    return scan_bracketed_span_end(s, lexer, marker);
  case SpanBracketedAndSingle:
    return scan_span_end(s, lexer, marker, false);
  case SpanBracketedAndSingleNoWhitespace:
    return scan_span_end(s, lexer, marker, true);
  default:
    return false;
  }
}

// Returns true if the lookahead matches the `top` end marker.
// For bracketed forms `consumed_marker` is set to true as the scanner advances.
static bool try_consume_span_end_marker(Scanner *s, TSLexer *lexer,
                                        const Inline *top,
                                        bool *consumed_marker) {
  *consumed_marker = false;
  if (lexer->lookahead != inline_marker(top->type)) {
    return false;
  }
  if (inline_span_type(top->type) != SpanBracketed) {
    return true;
  }
  // Bracketed form, need to advance to check.
  advance(s, lexer);
  *consumed_marker = true;
  if (lexer->lookahead == '}') {
    return true;
  }
  return false;
}

// Scan until `c`, aborting if an ending marker for the `top` element is
// found.
static bool scan_until(Scanner *s, TSLexer *lexer, char c, const Inline *top) {
  while (!lexer->eof(lexer)) {
    // Check target before span-end so `[ref]`'s `]` beats an outer `]` close.
    if (lexer->lookahead == c) {
      return true;
    }
    if (top) {
      bool consumed_marker = false;
      if (try_consume_span_end_marker(s, lexer, top, &consumed_marker)) {
        return false;
      }
      if (consumed_marker) {
        continue;
      }
    }
    if (lexer->lookahead == '\\') {
      advance(s, lexer);
      advance(s, lexer);
    } else if (lexer->lookahead == '\n') {
      // One newline is ok in inline spans, but not several in a row.
      advance(s, lexer);
      consume_whitespace(s, lexer);
      if (lexer->lookahead == '\n') {
        return false;
      }
    } else {
      advance(s, lexer);
    }
  }
  return false;
}

// Scan to the matching `]` for an already-consumed `[`, counting nested
// brackets. Aborts if `top`'s close marker appears inside the region
// (e.g. `*![*](y)` would close enclosing strong).
static bool scan_balanced_close_bracket(Scanner *s, TSLexer *lexer,
                                        const Inline *top) {
  int depth = 1;
  while (!lexer->eof(lexer)) {
    // Match own `]` first before wrapping `[]` tries to close.
    // In for example: `[[a](b)](c)`.
    if (lexer->lookahead == ']') {
      depth--;
      if (depth == 0) {
        return true;
      }
      advance(s, lexer);
      continue;
    }

    if (top) {
      bool consumed_marker = false;
      if (try_consume_span_end_marker(s, lexer, top, &consumed_marker)) {
        return false;
      }
      if (consumed_marker) {
        continue;
      }
    }

    if (lexer->lookahead == '[') {
      depth++;
      advance(s, lexer);
    } else if (lexer->lookahead == '\\') {
      advance(s, lexer);
      if (!lexer->eof(lexer)) {
        advance(s, lexer);
      }
    } else if (lexer->lookahead == '\n') {
      advance(s, lexer);
      consume_whitespace(s, lexer);
      if (lexer->lookahead == '\n') {
        return false;
      }
    } else {
      advance(s, lexer);
    }
  }
  return false;
}

// Validates the destination/label trailing part of a link or image structure.
// Lexer should be positioned just past the closing `]` of the description/text.
// Doesn't balance parens since djot URLs terminate at the first unescaped `)`.
static bool scan_link_destination_or_label(Scanner *s, TSLexer *lexer,
                                           const Inline *top) {
  if (lexer->lookahead == '(') {
    advance(s, lexer);
    return scan_until(s, lexer, ')', top);
  } else if (lexer->lookahead == '[') {
    advance(s, lexer);
    if (lexer->lookahead == ']') {
      // Collapsed `[]`.
      return true;
    }
    return scan_until(s, lexer, ']', top);
  }
  return false;
}

// Zero-width gate that stops image early if `![` isn't closed by a `]`.
// Also checks for "shorter element wins" precedence like `*![*](y)`
static bool parse_image_open_check(Scanner *s, TSLexer *lexer,
                                   const bool *valid_symbols) {
  if (!valid_symbols[IMAGE_OPEN_CHECK]) {
    return false;
  }
  const Inline *top = peek_inline(s);

  if (!scan_balanced_close_bracket(s, lexer, top)) {
    return false;
  }
  advance(s, lexer);
  if (!scan_link_destination_or_label(s, lexer, top)) {
    return false;
  }

  lexer->result_symbol = IMAGE_OPEN_CHECK;
  return true;
}

// Validate the `(...)` / `[ref]` / `[]` / `{...}` trailer of a bracketed
// text. Lexer must be just past the closing `]`.
static bool scan_bracketed_text_trailer(Scanner *s, TSLexer *lexer,
                                        const Inline *top) {
  if (lexer->lookahead == '{') {
    advance(s, lexer);
    return scan_until(s, lexer, '}', top);
  }
  return scan_link_destination_or_label(s, lexer, top);
}

// Zero-width gate: emit only if a full `[...](...)` / `[...][ref]` /
// `[...][]` / `[...]{...}` shape follows AND `top`'s close marker doesn't
// land inside the region. Example: `*[*](y)` rejects, strong wins.
static bool parse_bracketed_text_open_check(Scanner *s, TSLexer *lexer,
                                            const bool *valid_symbols) {
  if (!valid_symbols[BRACKETED_TEXT_OPEN_CHECK]) {
    return false;
  }
  const Inline *top = peek_inline(s);
  // Build a synthetic `top` from any pending opener to prevent
  // `*[*](y)` to accept a link.
  Inline synthetic_top;
  char pending = pending_opener_marker(s->state);
  if (top == NULL && pending != 0) {
    synthetic_top.type = (pending == '_') ? EMPHASIS : STRONG;
    synthetic_top.data = 0;
    top = &synthetic_top;
  }

  if (!scan_balanced_close_bracket(s, lexer, top)) {
    return false;
  }
  advance(s, lexer);

  if (!scan_bracketed_text_trailer(s, lexer, top)) {
    return false;
  }

  s->state &= ~STATE_PENDING_OPENER_MASK;
  lexer->result_symbol = BRACKETED_TEXT_OPEN_CHECK;
  return true;
}

// Consume a `]` and decrement the open SQUARE_BRACKET_SPAN's data counter.
// Exists separately from `parse_span_end` because state mutations on
// `return false` get rolled back. Example: `![[a]](u)` nets the inner
// `[]` pair to 0 here so the outer `]` can emit as SPAN_END.
static bool parse_square_bracket_span_text_close(Scanner *s, TSLexer *lexer) {
  if (lexer->lookahead != ']') {
    return false;
  }
  Inline *target = find_inline(s, SQUARE_BRACKET_SPAN);
  if (!target || target->data == 0) {
    return false;
  }
  --target->data;
  advance(s, lexer);
  lexer->mark_end(lexer);
  lexer->result_symbol = SQUARE_BRACKET_SPAN_TEXT_CLOSE;
  return true;
}

// Consume the `<` of an autolink.
//
// An autolink holds a url or an email address: there's a `:` or an `@` between
// its `<` and the `>` that closes it, and no whitespace and no other `<`.
//
// Any other character may be in there, also one that would begin or end other
// markup. So the whole of `<a:_b_>` is an autolink, and this decides it before
// the parser reads on. In `<_a_>`, the `<` and the `>` are text around an
// emphasis.
static bool parse_autolink_begin(TSLexer *lexer) {
  if (lexer->lookahead != '<') {
    return false;
  }
  // Not `advance`, which skips a carriage return.
  lexer->advance(lexer, false);
  lexer->mark_end(lexer);
  bool is_url_or_email = false;
  while (!lexer->eof(lexer)) {
    int32_t c = lexer->lookahead;
    if (c == '>') {
      lexer->result_symbol = AUTOLINK_BEGIN;
      return is_url_or_email;
    }
    if (c == '<' || c == ' ' || ('\t' <= c && c <= '\r')) {
      return false;
    }
    if (c == ':' || c == '@') {
      is_url_or_email = true;
    }
    lexer->advance(lexer, false);
  }
  return false;
}

// Set bracket start state by peeking ahead.
// Blocks `(`/`{` fallback when a link/span will succeed instead.
static void update_square_bracket_lookahead_states(Scanner *s, TSLexer *lexer,
                                                   Inline *top) {
  s->state &= ~STATE_BRACKET_STARTS_INLINE_LINK;
  s->state &= ~STATE_BRACKET_STARTS_SPAN;

  const Inline *top_inline = NULL;
  Inline synthetic_top;
  char pending = pending_opener_marker(s->state);
  if (top) {
    top_inline = top;
  } else if (pending != 0) {
    // Synthetic top from pending: matches what the opener fork would see
    // since the stack hides it. Without this, `*[*](y)` would set
    // STATE_BRACKET_STARTS_INLINE_LINK and the trailing `(...)` couldn't
    // fall back after the gate rejected the link.
    synthetic_top.type = (pending == '_') ? EMPHASIS : STRONG;
    synthetic_top.data = 0;
    top_inline = &synthetic_top;
  }
  // Clear pending after read; otherwise a later `[` sees a stale marker.
  s->state &= ~STATE_PENDING_OPENER_MASK;

  if (!scan_until(s, lexer, ']', top_inline)) {
    return;
  }
  advance(s, lexer);

  if (lexer->lookahead == '(') {
    if (scan_until(s, lexer, ')', top_inline)) {
      s->state |= STATE_BRACKET_STARTS_INLINE_LINK;
    }
  } else if (lexer->lookahead == '{') {
    // Naive attribute scan; may false-positive on invalid attributes.
    if (scan_until(s, lexer, '}', top_inline)) {
      s->state |= STATE_BRACKET_STARTS_SPAN;
    }
  }
}

// Look ahead within the current list paragraph, stopping at blank lines or
// dedented content. The caller emits a zero-width gate without marking the
// lookahead as part of the token.
static bool scan_for_list_span_close(Scanner *s, TSLexer *lexer, char c) {
  Block *list = find_list(s);
  while (!lexer->eof(lexer)) {
    char ch = lexer->lookahead;
    if (ch == '\n' || ch == '\r') {
      advance(s, lexer);
      uint8_t indent = consume_whitespace(s, lexer);
      if (lexer->eof(lexer) || lexer->lookahead == '\n' ||
          indent < list->data) {
        return false;
      }
      continue;
    }
    if (ch == c) {
      return true;
    }
    if (ch == '\\') {
      advance(s, lexer);
      if (lexer->eof(lexer)) {
        return false;
      }
    }
    advance(s, lexer);
  }
  return false;
}

static bool check_non_whitespace(Scanner *s, TSLexer *lexer) {
  switch (lexer->lookahead) {
  case ' ':
  case '\t':
  case '\r':
  case '\n':
    return false;
  default:
    lexer->result_symbol = NON_WHITESPACE_CHECK;
    s->state |= STATE_AFTER_NON_WHITESPACE_CHECK;
    return true;
  }
}

static bool mark_span_begin(Scanner *s, TSLexer *lexer,
                            const bool *valid_symbols, InlineType inline_type,
                            TokenType token) {
  // The fallback branch only counts open tags; the else branch below pushes
  // and would overflow serialization on pathological nesting, so refuse there.
  if (!valid_symbols[IN_FALLBACK] && inline_stack_full(s)) {
    return false;
  }
  Inline *top = peek_inline(s);
  // Keep emphasis/strong lookahead inside the list paragraph so a shifted
  // GLR parse cannot pair one item's closing marker with the next item's
  // opening marker. Indented continuation lines remain eligible.
  if (is_single_emphasis_or_strong(inline_type) &&
      !valid_symbols[IN_FALLBACK] && find_list(s) != NULL) {
    if (!scan_for_list_span_close(s, lexer, inline_marker(inline_type))) {
      return false;
    }
  }
  // A single `*`/`_` is always followed by a whitespace check.
  // This detects the single-character version and ignores the double variant
  // and stores it. Needed to parse `*[*](y)*` as strong.
  bool prev_was_nws_check = (s->state & STATE_AFTER_NON_WHITESPACE_CHECK) != 0;
  bool single_form_with_bracket = prev_was_nws_check && lexer->lookahead == '[';
  s->state &= ~STATE_AFTER_NON_WHITESPACE_CHECK;
  if (single_form_with_bracket && is_single_emphasis_or_strong(inline_type)) {
    s->state = (s->state & ~STATE_PENDING_OPENER_MASK) |
               encode_pending_opener(inline_marker(inline_type));
  }
  // If IN_FALLBACK is valid then it means we're processing the
  // `_symbol_fallback` branch (see `grammar.js`).
  if (valid_symbols[IN_FALLBACK]) {
    // There's a challenge when we have multiple elements inside an inline
    // link:
    //
    //     [x](a_b_c_d_e)
    //
    // Because of the dynamic precedence treesitter will not parse this as a
    // link but as some fallback characters and then some emphasis.
    //
    // To prevent this we don't allow the parsing of `(` when it's a fallback
    // symbol if we can scan ahead and see that we should be able to parse it
    // as a link, stopping the contained emphasis from being considered.
    //
    // This is done here at `[` as a fallback character so when we reach `(`
    // we can abort and prune that branch (since we should parse it as a
    // link).
    if (inline_type == SQUARE_BRACKET_SPAN) {
      update_square_bracket_lookahead_states(s, lexer, top);
    }

    // This is where we've reached the `(` in:
    //
    //     [x](a_b_c_d_e)
    //
    // and if `STATE_BRACKET_CAN_START_INLINE_LINK` is true then we should
    // prune the branch and instead treat it as a link.
    if (inline_type == PARENS_SPAN &&
        (s->state & STATE_BRACKET_STARTS_INLINE_LINK)) {
      return false;
    }

    // For spans `[text]{.class}` we use the same mechanism to solve
    // precedence in this example:
    //
    //     [_]{.c}_
    //
    // Where we'll block at `{` if we should instead treat it as a span.
    if (inline_type == CURLY_BRACKET_SPAN &&
        (s->state & STATE_BRACKET_STARTS_SPAN)) {
      return false;
    }

    // If there's multiple valid opening spans, for example:
    //
    //      {_ {_ a_
    //
    // Then we should choose the shorter one and the first `{_`
    // should be regarded as regular text.
    // To handle this case we count the number of opening tags
    // an open element has and when we try to close an element with
    // open tags then we issue an error (in `parse_span_end`).
    //
    // The reason we're not immediately issuing an error here
    // is that spans might be nested, for example:
    //
    //      _a _b_ a_
    //
    // If we issue an error here at `_b` then we won't find the nested
    // emphasis. The solution i found was to do the check when closing the
    // span instead.
    Inline *open = find_inline(s, inline_type);
    if (open != NULL) {
      ++open->data;
    }
    // We need to output the token common to both the fallback symbol and
    // the span so the resolver will detect the collision.
    lexer->result_symbol = token;
    return true;
  } else {
    // Reset blocking states when the correct branch was chosen.
    if (inline_type == PARENS_SPAN) {
      s->state &= ~STATE_BRACKET_STARTS_INLINE_LINK;
    } else if (inline_type == CURLY_BRACKET_SPAN) {
      s->state &= ~STATE_BRACKET_STARTS_SPAN;
    }

    InlineType to_push = inline_type;

    // Push the bracketed variant for emphasis/strong openers
    // when there's no preceding no whitespace check.
    if (inline_type == EMPHASIS && !prev_was_nws_check) {
      to_push = EMPHASIS_BRACKETED;
    } else if (inline_type == STRONG && !prev_was_nws_check) {
      to_push = STRONG_BRACKETED;
    }

    lexer->result_symbol = token;
    push_inline(s, to_push, 0);
    return true;
  }
}

// Parse a span ending token, either `_` or `_}`.
static bool parse_span_end(Scanner *s, TSLexer *lexer, InlineType element,
                           TokenType token) {
  // if (!scan_span_end_element(s, lexer, element)) {
  //   return false;
  // }
  // Only close the topmost element, so in:
  //
  //    _a *b_
  //
  // The `*` isn't allowed to open a span, and that branch should not be
  // valid.
  Inline *top = peek_inline(s);
  if (!top || inline_type_family(top->type) != element) {
    return false;
  }
  // If we've chosen any fallback symbols inside the span then we
  // should not accept the span.
  if (top->data > 0) {
    return false;
  }

  if (!scan_span_end_marker(s, lexer, element)) {
    return false;
  }

  lexer->mark_end(lexer);
  lexer->result_symbol = token;
  remove_inline(s);
  return true;
}

// Parse a span delimited with `marker`, with `_`, `{_`, and `_}` being valid
// delimiters.
static bool parse_span(Scanner *s, TSLexer *lexer, const bool *valid_symbols,
                       InlineType element) {
  TokenType begin_token = inline_begin_token(element);
  TokenType end_token = inline_end_token(element);
  if (!valid_symbols[begin_token] && !valid_symbols[end_token]) {
    return false;
  }
  // End-only early-out: lookahead must be the marker char (or whitespace for a
  // bracketed close that absorbs a trailing space).
  if (!valid_symbols[begin_token]) {
    bool ws_close =
        inline_span_type(element) == SpanBracketedAndSingleNoWhitespace &&
        check_inline_whitespace(lexer);
    if (lexer->lookahead != inline_marker(element) && !ws_close) {
      return false;
    }
  }
  if (valid_symbols[end_token] &&
      parse_span_end(s, lexer, element, end_token)) {
    return true;
  }
  if (valid_symbols[begin_token] &&
      mark_span_begin(s, lexer, valid_symbols, element, begin_token)) {
    return true;
  }
  return false;
}

// A block quote is a sequence of lines that each begin with `>`, so a blank
// line without a marker ends every open block quote:
//
//    > a
//
//    > b
//
// is two block quotes.
//
// This closes the innermost open block while a block quote is still open,
// without consuming the blank line. It's called again for the next block
// until the outermost block quote has been closed, and first then is the blank
// line consumed, so a `>` on the next line begins a new block quote.
static bool parse_block_quote_end_at_blankline(Scanner *s, TSLexer *lexer,
                                               const bool *valid_symbols) {
  // The paragraph should end before the blank line, not include it.
  if (valid_symbols[CLOSE_PARAGRAPH]) {
    lexer->result_symbol = CLOSE_PARAGRAPH;
    return true;
  }

  Block *top = peek_block(s);
  if (is_list(top->type)) {
    // A list inside the block quote needs to end its list item
    // before the list itself can be closed.
    if (valid_symbols[INDENTED_CONTENT_SPACER]) {
      lexer->result_symbol = INDENTED_CONTENT_SPACER;
      return true;
    }
    if (valid_symbols[LIST_ITEM_END]) {
      lexer->result_symbol = LIST_ITEM_END;
      s->blocks_to_close = 1;
      return true;
    }
    return false;
  }

  if (valid_symbols[BLOCK_CLOSE]) {
    lexer->result_symbol = BLOCK_CLOSE;
    remove_block(s);
    return true;
  }
  return false;
}

// May the next token be the first of its line?
// If not, the scanner needn't ask for the column, see `LineStart`.
static bool may_be_at_line_start(Scanner *s, TSLexer *lexer) {
  switch (s->line_start) {
  case LINE_BEGINS_WITH_TEXT:
  case LINE_BEGINS_WITH_MARKER:
    return false;
  case LINE_BEGINS_WITH_WHITESPACE:
    return is_whitespace_or_end_next(lexer);
  default:
    return true;
  }
}

bool tree_sitter_djot_external_scanner_scan(void *payload, TSLexer *lexer,
                                            const bool *valid_symbols) {
  Scanner *s = (Scanner *)payload;

#ifdef DJOT_SCANNER_DEBUG
  printf("SCAN\n");
  dump(s, lexer);
  dump_some_valid_symbols(valid_symbols);
#endif

  // Mark end right from the start and then when outputting results
  // we mark it again to make it consume.
  // I found it easier to opt-in to consume tokens.
  lexer->mark_end(lexer);
  s->state &= ~STATE_CONSUMED_INDENT_AT_SCAN_START;
  // Needs to be checked before a carriage return is skipped.
  bool at_line_start = may_be_at_line_start(s, lexer) &&
                       lexer->get_column(lexer) == 0;
  bool after_marker = s->line_start == LINE_BEGINS_WITH_MARKER;
  // Not in a scan for an error, whose state tells the parser if it moved on.
  if (!valid_symbols[ERROR]) {
    s->line_start =
        at_line_start ? line_start_next(lexer) : LINE_BEGINS_WITH_TEXT;
  }
  // Important to remember to skip all carriage returns.
  if (lexer->lookahead == '\r') {
    advance(s, lexer);
  }
  if (at_line_start) {
    s->state &= ~STATE_BLOCK_ATTRIBUTE_TRAILING;
    s->indent = consume_whitespace(s, lexer);
    if (s->indent > 0) {
      s->state |= STATE_CONSUMED_INDENT_AT_SCAN_START;
    }
  }
  // The scans below start here, after the line's indentation.
  s->advanced = 0;
  bool is_newline = lexer->lookahead == '\n';
  // Leading whitespace has been consumed above.
  bool is_blankline = at_line_start && is_newline;

  if (is_newline) {
    s->block_quote_level = 0;
  }

#ifdef DJOT_SCANNER_DEBUG
  printf("Setup whitespace\n");
  printf("  block_quote_level: %u\n", s->block_quote_level);
  printf("  indent: %u\n", s->indent);
  printf("  is_newline: %b\n", is_newline);
  printf("---\n");
#endif

  if (valid_symbols[ERROR]) {
    lexer->result_symbol = ERROR;
    return true;
  }

  if (is_newline && valid_symbols[COMMENT_NEWLINE] &&
      parse_comment_newline(s, lexer)) {
    return true;
  }

  if (valid_symbols[BLOCK_CLOSE] && handle_blocks_to_close(s, lexer)) {
    return true;
  }
  // The above shouldn't allow us to continue past this point,
  // but it may happen if we've encountered a bug somewhere.
#ifdef DJOT_SCANNER_DEBUG
  assert(s->blocks_to_close == 0);
#else
  if (s->blocks_to_close > 0) {
    return ERROR;
  }
#endif

  // Please note that the parse ordering here is quite messy and there's
  // a lot of order dependencies implicit in the implementation.
  // One day we should clean it up but for now just be aware that
  // it's not possible to simply reorder these however we want.

  // A blank line ends open block quotes, see
  // `parse_block_quote_end_at_blankline`.
  bool blankline_ends_block_quote = is_blankline && s->open_inline.size == 0 &&
                                    find_block(s, BLOCK_QUOTE) != NULL;
  if (blankline_ends_block_quote &&
      parse_block_quote_end_at_blankline(s, lexer, valid_symbols)) {
    return true;
  }

  if (valid_symbols[BLOCK_CLOSE] &&
      close_list_nested_block_if_needed(s, lexer, !is_newline)) {
    return true;
  }

  // The blank line shouldn't be consumed inside a block quote that it ends.
  if (is_newline && !blankline_ends_block_quote &&
      parse_newline(s, lexer, valid_symbols, is_blankline)) {
    return true;
  }
  // The last table row of a file that doesn't end with a newline, or a row with
  // spaces after its last `|`. Otherwise the spaces begin a cell, and no token
  // of this scanner begins with them.
  if (valid_symbols[TABLE_ROW_END_NEWLINE] &&
      (lexer->eof(lexer) || check_inline_whitespace(lexer))) {
    return parse_table_end_newline(s, lexer);
  }

  if (valid_symbols[BLOCK_ATTRIBUTE_END] &&
      parse_block_attribute_end(s, lexer)) {
    return true;
  }

  if (valid_symbols[BLOCK_ATTRIBUTE_QUOTE_CONTINUATION] &&
      parse_block_attribute_quote_continuation(s, lexer, at_line_start)) {
    return true;
  }

  // A verbatim may be the first thing in a span, as in "*`a`*". The marker of the
  // span needs this check before the verbatim begins.
  if (valid_symbols[NON_WHITESPACE_CHECK] && lexer->lookahead == '`' &&
      check_non_whitespace(s, lexer)) {
    return true;
  }
  // Needs to be done before indented content spacer and list item continuation
  if (lexer->lookahead == '`' && parse_backtick(s, lexer, valid_symbols)) {
    return true;
  }
  if (lexer->lookahead == ':' &&
      parse_colon(s, lexer, valid_symbols, after_marker)) {
    return true;
  }

  if (valid_symbols[INDENTED_CONTENT_SPACER] &&
      parse_indented_content_spacer(s, lexer, is_newline)) {
    return true;
  }

  if (valid_symbols[LIST_ITEM_CONTINUATION] &&
      parse_list_item_continuation(s, lexer)) {
    return true;
  }
  if (valid_symbols[FOOTNOTE_CONTINUATION] &&
      parse_footnote_continuation(s, lexer)) {
    return true;
  }

  // Verbatim content parsing is responsible for setting VERBATIM_END
  // for normal instances as well.
  if (valid_symbols[VERBATIM_CONTENT] && parse_verbatim_content(s, lexer)) {
    return true;
  }

  if (valid_symbols[CLOSE_PARAGRAPH] && parse_close_paragraph(s, lexer)) {
    return true;
  }
  if (valid_symbols[FOOTNOTE_END] && parse_footnote_end(s, lexer)) {
    return true;
  }
  if (valid_symbols[LINK_REF_DEF_LABEL_END] &&
      parse_link_ref_def_label_end(s, lexer)) {
    return true;
  }

  // End previous list item before opening new ones.
  if (valid_symbols[LIST_ITEM_END] &&
      parse_list_item_end(s, lexer, valid_symbols)) {
    return true;
  }

  bool at_bracket = lexer->lookahead == '>';
  if (parse_block_quote(s, lexer, valid_symbols)) {
    return true;
  }
  // The scan for a block quote marker skips a `>` that is none, as in `>- a`.
  // The line is text, so no other block begins after the `>`. It may only
  // continue a heading.
  if (at_bracket && s->advanced == 1 &&
      lexer->lookahead != ' ' && lexer->lookahead != '\n') {
    Block *top = peek_block(s);
    if (valid_symbols[HEADING_CONTINUATION] && top && top->type == HEADING) {
      lexer->result_symbol = HEADING_CONTINUATION;
      return true;
    }
    return false;
  }
  if (parse_heading(s, lexer, valid_symbols)) {
    return true;
  }

  if (valid_symbols[IMAGE_OPEN_CHECK] &&
      parse_image_open_check(s, lexer, valid_symbols)) {
    return true;
  }

  if (valid_symbols[BRACKETED_TEXT_OPEN_CHECK] &&
      parse_bracketed_text_open_check(s, lexer, valid_symbols)) {
    return true;
  }

  switch (lexer->lookahead) {
  case '[':
    if (parse_open_bracket(s, lexer, valid_symbols)) {
      return true;
    }
    break;
  case ']':
    if (valid_symbols[SQUARE_BRACKET_SPAN_TEXT_CLOSE] &&
        parse_square_bracket_span_text_close(s, lexer)) {
      return true;
    }
    break;
  case '-':
    if (parse_dash(s, lexer, valid_symbols)) {
      return true;
    }
    break;
  case '*':
    if (parse_star(s, lexer, valid_symbols)) {
      return true;
    }
    break;
  case '+':
    if (parse_plus(s, lexer, valid_symbols)) {
      return true;
    }
    break;
  case '|':
    if (parse_table_begin(s, lexer, valid_symbols)) {
      return true;
    }
    break;
  case '{':
    if (parse_open_curly_bracket(s, lexer, valid_symbols)) {
      return true;
    }
    break;
  case '%':
  case '}':
    if (parse_comment_end(s, lexer, valid_symbols)) {
      return true;
    }
    break;
  default:
    break;
  }

  if (valid_symbols[NON_WHITESPACE_CHECK] && check_non_whitespace(s, lexer)) {
    return true;
  }

  // Span scanning for inline elements, implemented
  // in the same way to have consistent precedence handling.
  if (parse_span(s, lexer, valid_symbols, EMPHASIS)) {
    return true;
  }
  if (parse_span(s, lexer, valid_symbols, STRONG)) {
    return true;
  }
  if (parse_span(s, lexer, valid_symbols, SUPERSCRIPT)) {
    return true;
  }
  if (parse_span(s, lexer, valid_symbols, SUBSCRIPT)) {
    return true;
  }
  if (parse_span(s, lexer, valid_symbols, HIGHLIGHTED)) {
    return true;
  }
  if (parse_span(s, lexer, valid_symbols, INSERT)) {
    return true;
  }
  if (parse_span(s, lexer, valid_symbols, DELETE)) {
    return true;
  }
  if (parse_span(s, lexer, valid_symbols, PARENS_SPAN)) {
    return true;
  }
  if (parse_span(s, lexer, valid_symbols, CURLY_BRACKET_SPAN)) {
    return true;
  }
  if (parse_span(s, lexer, valid_symbols, SQUARE_BRACKET_SPAN)) {
    return true;
  }

  // Must precede the ordered-list marker scan below as that scan advances
  // the lexer even when no marker fires, breaking later TABLE_CELL_END spans.
  if (valid_symbols[TABLE_CAPTION_END] && parse_table_caption_end(s, lexer)) {
    return true;
  }
  if (valid_symbols[TABLE_CAPTION_BEGIN] &&
      parse_table_caption_begin(s, lexer)) {
    return true;
  }

  if (valid_symbols[TABLE_CELL_END] && parse_table_cell_end(s, lexer)) {
    return true;
  }

  if (valid_symbols[HARD_LINE_BREAK] && parse_hard_line_break(s, lexer)) {
    return true;
  }

  // The scans above may have skipped other markup without a match. A list marker
  // begins its block, so don't look for one after what they skipped, as after
  // the link in `[x](u) (y) z`.
  //
  // Outside the switch since list-close and marker-scan can conflict.
  // Gated to skip the alphanumeric walk in inline contexts.
  TokenType ordered_list_marker = IGNORED;
  if (s->advanced == 0 &&
      (any_ordered_list_marker(valid_symbols) ||
       (valid_symbols[BLOCK_CLOSE] && find_list(s) != NULL))) {
    ordered_list_marker = scan_ordered_list_marker_token(s, lexer);
    if (ordered_list_marker != IGNORED &&
        handle_ordered_list_marker(s, lexer, valid_symbols,
                                   ordered_list_marker)) {
      return true;
    }
  }

  // May scan a complete list marker, which we can't do before checking if
  // we should output the list marker itself.
  // Yeah, the order dependencies aren't very nice.
  if (valid_symbols[BLOCK_CLOSE] &&
      try_close_different_typed_list(s, lexer, ordered_list_marker)) {
    return true;
  }

  // Only at the end of the file itself, and not after text that a scan above
  // skipped, such as the second `#` in `# #`.
  if (valid_symbols[EOF_OR_NEWLINE] && lexer->eof(lexer) && s->advanced == 0) {
    lexer->result_symbol = EOF_OR_NEWLINE;
    return true;
  }

  // The token may not take in a space before the `<`: neither the indentation of
  // the line, nor what the scans above have skipped without a match, as in
  // `*a <b:c>*`.
  if (valid_symbols[AUTOLINK_BEGIN] && s->advanced == 0 &&
      !(s->state & STATE_CONSUMED_INDENT_AT_SCAN_START) &&
      parse_autolink_begin(lexer)) {
    return true;
  }

  return false;
}

static void reset(Scanner *s) {
  // Use array_clear, not array_init (init nulls `contents` and leaks the
  // buffer).
  array_clear(&s->open_inline);
  array_clear(&s->open_blocks);
  s->blocks_to_close = 0;
  s->block_quote_level = 0;
  s->indent = 0;
  s->state = 0;
  s->line_start = LINE_UNKNOWN;
  s->advanced = 0;
}

void *tree_sitter_djot_external_scanner_create() {
  Scanner *s = (Scanner *)ts_malloc(sizeof(Scanner));
  array_init(&s->open_blocks);
  array_init(&s->open_inline);
  reset(s);
  return s;
}

void tree_sitter_djot_external_scanner_destroy(void *payload) {
  Scanner *s = (Scanner *)payload;
  array_delete(&s->open_blocks);
  array_delete(&s->open_inline);
  ts_free(s);
}

unsigned tree_sitter_djot_external_scanner_serialize(void *payload,
                                                     char *buffer) {
  Scanner *s = (Scanner *)payload;
  unsigned size = 0;
  buffer[size++] = (char)s->blocks_to_close;
  buffer[size++] = (char)s->block_quote_level;
  buffer[size++] = (char)s->indent;
  buffer[size++] = (char)s->state;
  buffer[size++] = (char)s->line_start;

  buffer[size++] = (char)s->open_blocks.size;
  for (size_t i = 0; i < s->open_blocks.size; ++i) {
    Block *b = array_get(&s->open_blocks, i);
    buffer[size++] = (char)b->type;
    buffer[size++] = (char)b->data;
  }

  for (size_t i = 0; i < s->open_inline.size; ++i) {
    Inline *x = array_get(&s->open_inline, i);
    buffer[size++] = (char)x->type;
    buffer[size++] = (char)x->data;
  }

  return size;
}

void tree_sitter_djot_external_scanner_deserialize(void *payload,
                                                   const char *buffer,
                                                   unsigned length) {
  Scanner *s = (Scanner *)payload;
  reset(s);
  if (length > 0) {
    size_t size = 0;
    s->blocks_to_close = (uint8_t)buffer[size++];
    s->block_quote_level = (uint8_t)buffer[size++];
    s->indent = (uint8_t)buffer[size++];
    s->state = (uint8_t)buffer[size++];
    s->line_start = (uint8_t)buffer[size++];

    uint8_t open_blocks = (uint8_t)buffer[size++];
    while (open_blocks-- > 0) {
      BlockType type = (BlockType)buffer[size++];
      uint8_t level = (uint8_t)buffer[size++];
      push_block(s, type, level);
    }
    while (size < length) {
      InlineType type = (InlineType)buffer[size++];
      uint8_t data = (uint8_t)buffer[size++];
      push_inline(s, type, data);
    }
  }
}

#ifdef DJOT_SCANNER_DEBUG

static char *token_type_s(TokenType t) {
  switch (t) {
  case IGNORED:
    return "IGNORED";

  case BLOCK_CLOSE:
    return "BLOCK_CLOSE";
  case EOF_OR_NEWLINE:
    return "EOF_OR_NEWLINE";
  case NEWLINE:
    return "NEWLINE";
  case NEWLINE_INLINE:
    return "NEWLINE_INLINE";
  case NON_WHITESPACE_CHECK:
    return "NON_WHITESPACE_CHECK";
  case HARD_LINE_BREAK:
    return "HARD_LINE_BREAK";

  case HEADING_BEGIN:
    return "HEADING";
  case HEADING_CONTINUATION:
    return "HEADING_CONTINUATION";
  case DIV_OPENER_CHECK:
    return "DIV_OPENER_CHECK";
  case DIV_BEGIN:
    return "DIV_BEGIN";
  case DIV_END:
    return "DIV_END";
  case CODE_BLOCK_BEGIN:
    return "CODE_BLOCK_BEGIN";
  case CODE_BLOCK_END:
    return "CODE_BLOCK_END";
  case LIST_MARKER_DASH:
    return "LIST_MARKER_DASH";
  case LIST_MARKER_STAR:
    return "LIST_MARKER_STAR";
  case LIST_MARKER_PLUS:
    return "LIST_MARKER_PLUS";
  case LIST_MARKER_TASK_BEGIN:
    return "LIST_MARKER_TASK_BEGIN";
  case LIST_MARKER_DEFINITION:
    return "LIST_MARKER_DEFINITION";
  case LIST_MARKER_DECIMAL_PERIOD:
    return "LIST_MARKER_DECIMAL_PERIOD";
  case LIST_MARKER_LOWER_ALPHA_PERIOD:
    return "LIST_MARKER_LOWER_ALPHA_PERIOD";
  case LIST_MARKER_UPPER_ALPHA_PERIOD:
    return "LIST_MARKER_UPPER_ALPHA_PERIOD";
  case LIST_MARKER_LOWER_ROMAN_PERIOD:
    return "LIST_MARKER_LOWER_ROMAN_PERIOD";
  case LIST_MARKER_UPPER_ROMAN_PERIOD:
    return "LIST_MARKER_UPPER_ROMAN_PERIOD";
  case LIST_MARKER_DECIMAL_PAREN:
    return "LIST_MARKER_DECIMAL_PAREN";
  case LIST_MARKER_LOWER_ALPHA_PAREN:
    return "LIST_MARKER_LOWER_ALPHA_PAREN";
  case LIST_MARKER_UPPER_ALPHA_PAREN:
    return "LIST_MARKER_UPPER_ALPHA_PAREN";
  case LIST_MARKER_LOWER_ROMAN_PAREN:
    return "LIST_MARKER_LOWER_ROMAN_PAREN";
  case LIST_MARKER_UPPER_ROMAN_PAREN:
    return "LIST_MARKER_UPPER_ROMAN_PAREN";
  case LIST_MARKER_DECIMAL_PARENS:
    return "LIST_MARKER_DECIMAL_PARENS";
  case LIST_MARKER_LOWER_ALPHA_PARENS:
    return "LIST_MARKER_LOWER_ALPHA_PARENS";
  case LIST_MARKER_UPPER_ALPHA_PARENS:
    return "LIST_MARKER_UPPER_ALPHA_PARENS";
  case LIST_MARKER_LOWER_ROMAN_PARENS:
    return "LIST_MARKER_LOWER_ROMAN_PARENS";
  case LIST_MARKER_UPPER_ROMAN_PARENS:
    return "LIST_MARKER_UPPER_ROMAN_PARENS";
  case LIST_ITEM_CONTINUATION:
    return "LIST_ITEM_CONTINUATION";
  case LIST_ITEM_END:
    return "LIST_ITEM_END";
  case INDENTED_CONTENT_SPACER:
    return "INDENTED_CONTENT_SPACER";
  case CLOSE_PARAGRAPH:
    return "CLOSE_PARAGRAPH";
  case BLOCK_QUOTE_BEGIN:
    return "BLOCK_QUOTE_BEGIN";
  case BLOCK_QUOTE_CONTINUATION:
    return "BLOCK_QUOTE_CONTINUATION";
  case THEMATIC_BREAK_DASH:
    return "THEMATIC_BREAK_DASH";
  case THEMATIC_BREAK_STAR:
    return "THEMATIC_BREAK_STAR";
  case FOOTNOTE_MARK_BEGIN:
    return "FOOTNOTE_MARK_BEGIN";
  case FOOTNOTE_CONTINUATION:
    return "FOOTNOTE_CONTINUATION";
  case FOOTNOTE_END:
    return "FOOTNOTE_END";
  case LINK_REF_DEF_MARK_BEGIN:
    return "LINK_REF_DEF_MARK_BEGIN";
  case LINK_REF_DEF_LABEL_END:
    return "LINK_REF_DEF_LABEL_END";
  case TABLE_HEADER_BEGIN:
    return "TABLE_HEADER_BEGIN";
  case TABLE_SEPARATOR_BEGIN:
    return "TABLE_SEPARATOR_BEGIN";
  case TABLE_ROW_BEGIN:
    return "TABLE_ROW_BEGIN";
  case TABLE_ROW_END_NEWLINE:
    return "TABLE_ROW_END_NEWLINE";
  case TABLE_CONTINUES:
    return "TABLE_CONTINUES";
  case TABLE_CELL_END:
    return "TABLE_CELL_END";
  case TABLE_CAPTION_BEGIN:
    return "TABLE_CAPTION_BEGIN";
  case TABLE_CAPTION_END:
    return "TABLE_CAPTION_END";
  case BLOCK_ATTRIBUTE_BEGIN:
    return "BLOCK_ATTRIBUTE_BEGIN";
  case COMMENT_END_MARKER:
    return "COMMENT_END_MARKER";
  case COMMENT_CLOSE:
    return "COMMENT_CLOSE";
  case COMMENT_NEWLINE:
    return "COMMENT_NEWLINE";
  case BLOCK_ATTRIBUTE_END:
    return "BLOCK_ATTRIBUTE_END";
  case BLOCK_ATTRIBUTE_QUOTE_CONTINUATION:
    return "BLOCK_ATTRIBUTE_QUOTE_CONTINUATION";

  case VERBATIM_BEGIN:
    return "VERBATIM_BEGIN";
  case VERBATIM_END:
    return "VERBATIM_END";
  case VERBATIM_CONTENT:
    return "VERBATIM_CONTENT";

  case EMPHASIS_MARK_BEGIN:
    return "EMPHASIS_MARK_BEGIN";
  case EMPHASIS_END:
    return "EMPHASIS_END";
  case STRONG_MARK_BEGIN:
    return "STRONG_MARK_BEGIN";
  case STRONG_END:
    return "STRONG_END";
  case SUPERSCRIPT_MARK_BEGIN:
    return "SUPERSCRIPT_MARK_BEGIN";
  case SUPERSCRIPT_END:
    return "SUPERSCRIPT_END";
  case SUBSCRIPT_MARK_BEGIN:
    return "SUBSCRIPT_MARK_BEGIN";
  case SUBSCRIPT_END:
    return "SUBSCRIPT_END";
  case HIGHLIGHTED_MARK_BEGIN:
    return "HIGHLIGHTED_MARK_BEGIN";
  case HIGHLIGHTED_END:
    return "HIGHLIGHTED_END";
  case INSERT_MARK_BEGIN:
    return "INSERT_MARK_BEGIN";
  case INSERT_END:
    return "INSERT_END";
  case DELETE_MARK_BEGIN:
    return "DELETE_MARK_BEGIN";
  case DELETE_END:
    return "DELETE_END";

  case PARENS_SPAN_MARK_BEGIN:
    return "PARENS_SPAN_MARK_BEGIN";
  case PARENS_SPAN_END:
    return "PARENS_SPAN_END";
  case CURLY_BRACKET_SPAN_MARK_BEGIN:
    return "CURLY_BRACKET_SPAN_MARK_BEGIN";
  case CURLY_BRACKET_SPAN_END:
    return "CURLY_BRACKET_SPAN_END";
  case SQUARE_BRACKET_SPAN_MARK_BEGIN:
    return "SQUARE_BRACKET_SPAN_MARK_BEGIN";
  case SQUARE_BRACKET_SPAN_END:
    return "SQUARE_BRACKET_SPAN_END";

  case IMAGE_OPEN_CHECK:
    return "IMAGE_OPEN_CHECK";
  case BRACKETED_TEXT_OPEN_CHECK:
    return "BRACKETED_TEXT_OPEN_CHECK";
  case SQUARE_BRACKET_SPAN_TEXT_CLOSE:
    return "SQUARE_BRACKET_SPAN_TEXT_CLOSE";
  case AUTOLINK_BEGIN:
    return "AUTOLINK_BEGIN";

  case IN_FALLBACK:
    return "IN_FALLBACK";

  case ERROR:
    return "ERROR";
    // default:
    //   return "NOT IMPLEMENTED";
  }
}

static char *block_type_s(BlockType t) {
  switch (t) {
  case SECTION:
    return "SECTION";
  case HEADING:
    return "HEADING";
  case DIV:
    return "DIV";
  case BLOCK_QUOTE:
    return "BLOCK_QUOTE";
  case CODE_BLOCK:
    return "CODE_BLOCK";
  case FOOTNOTE:
    return "FOOTNOTE";
  case LINK_REF_DEF:
    return "LINK_REF_DEF";
  case TABLE_ROW:
    return "TABLE_ROW";
  case TABLE_CAPTION:
    return "TABLE_CAPTION";
  case LIST_DASH:
    return "LIST_DASH";
  case LIST_STAR:
    return "LIST_STAR";
  case LIST_PLUS:
    return "LIST_PLUS";
  case LIST_TASK:
    return "LIST_TASK";
  case LIST_DEFINITION:
    return "LIST_DEFINITION";
  case LIST_DECIMAL_PERIOD:
    return "LIST_DECIMAL_PERIOD";
  case LIST_LOWER_ALPHA_PERIOD:
    return "LIST_LOWER_ALPHA_PERIOD";
  case LIST_UPPER_ALPHA_PERIOD:
    return "LIST_UPPER_ALPHA_PERIOD";
  case LIST_LOWER_ROMAN_PERIOD:
    return "LIST_LOWER_ROMAN_PERIOD";
  case LIST_UPPER_ROMAN_PERIOD:
    return "LIST_UPPER_ROMAN_PERIOD";
  case LIST_DECIMAL_PAREN:
    return "LIST_DECIMAL_PAREN";
  case LIST_LOWER_ALPHA_PAREN:
    return "LIST_LOWER_ALPHA_PAREN";
  case LIST_UPPER_ALPHA_PAREN:
    return "LIST_UPPER_ALPHA_PAREN";
  case LIST_LOWER_ROMAN_PAREN:
    return "LIST_LOWER_ROMAN_PAREN";
  case LIST_UPPER_ROMAN_PAREN:
    return "LIST_UPPER_ROMAN_PAREN";
  case LIST_DECIMAL_PARENS:
    return "LIST_DECIMAL_PARENS";
  case LIST_LOWER_ALPHA_PARENS:
    return "LIST_LOWER_ALPHA_PARENS";
  case LIST_UPPER_ALPHA_PARENS:
    return "LIST_UPPER_ALPHA_PARENS";
  case LIST_LOWER_ROMAN_PARENS:
    return "LIST_LOWER_ROMAN_PARENS";
  case LIST_UPPER_ROMAN_PARENS:
    return "LIST_UPPER_ROMAN_PARENS";
    // default:
    //   return "NOT IMPLEMENTED";
  }
}

static char *inline_type_s(InlineType t) {
  switch (t) {
  case VERBATIM:
    return "VERBATIM";
  case EMPHASIS:
    return "EMPHASIS";
  case EMPHASIS_BRACKETED:
    return "EMPHASIS_BRACKETED";
  case STRONG:
    return "STRONG";
  case STRONG_BRACKETED:
    return "STRONG_BRACKETED";
  case SUPERSCRIPT:
    return "SUPERSCRIPT";
  case SUBSCRIPT:
    return "SUBSCRIPT";
  case HIGHLIGHTED:
    return "HIGHLIGHTED";
  case INSERT:
    return "INSERT";
  case DELETE:
    return "DELETE";
  case PARENS_SPAN:
    return "PARENS_SPAN";
  case CURLY_BRACKET_SPAN:
    return "CURLY_BRACKET_SPAN";
  case SQUARE_BRACKET_SPAN:
    return "SQUARE_BRACKET_SPAN";
  default:
    return "NOT IMPLEMENTED";
  }
}

static void dump_scanner(Scanner *s) {
  if (s->open_blocks.size == 0) {
    printf("0 open blocks\n");
  } else {

    printf("--- Open blocks: %u (last -> first)\n", s->open_blocks.size);
    for (size_t i = 0; i < s->open_blocks.size; ++i) {
      Block *b = array_get(&s->open_blocks, i);
      printf("  %d %s\n", b->data, block_type_s(b->type));
    }
    printf("---\n");
  }
  if (s->open_inline.size == 0) {
    printf("0 open inline\n");
  } else {
    printf("--- Open inline: %u (last -> first)\n", s->open_inline.size);
    for (size_t i = 0; i < s->open_inline.size; ++i) {
      Inline *x = array_get(&s->open_inline, i);
      printf("  %d %s\n", x->data, inline_type_s(x->type));
    }
    printf("---\n");
  }
  printf("  blocks_to_close: %d\n", s->blocks_to_close);
  printf("  block_quote_level: %u\n", s->block_quote_level);
  printf("  indent: %u\n", s->indent);
  printf("  state: %u\n", s->state);
  if (s->state & STATE_BRACKET_STARTS_SPAN) {
    printf("    STATE_BRACKET_STARTS_SPAN\n");
  }
  if (s->state & STATE_BRACKET_STARTS_INLINE_LINK) {
    printf("    STATE_BRACKET_STARTS_INLINE_LINK\n");
  }
  char pending = pending_opener_marker(s->state);
  if (pending != 0) {
    printf("    pending_opener: %c\n", pending);
  }
  printf("===\n");
}

static void dump(Scanner *s, TSLexer *lexer) {
  printf("=== Lookahead: ");
  if (lexer->eof(lexer)) {
    printf("eof\n");
  } else {
    printf("`%c`\n", lexer->lookahead);
  }
  dump_scanner(s);
}

static void dump_some_valid_symbols(const bool *valid_symbols) {
  if (valid_symbols[ERROR]) {
    printf("# In error recovery ALL SYMBOLS ARE VALID\n");
    return;
  }
  printf("# valid_symbols (shortened):\n");
  for (int i = 0; i <= ERROR; ++i) {
    switch (i) {
    case BLOCK_CLOSE:
    // case BLOCK_QUOTE_BEGIN:
    // case BLOCK_QUOTE_CONTINUATION:
    // case CLOSE_PARAGRAPH:
    case FOOTNOTE_MARK_BEGIN:
    case FOOTNOTE_END:
    case EOF_OR_NEWLINE:
    case NEWLINE:
    case NEWLINE_INLINE:
    case LINK_REF_DEF_MARK_BEGIN:
    case LINK_REF_DEF_LABEL_END:
    case SQUARE_BRACKET_SPAN_MARK_BEGIN:
    case SQUARE_BRACKET_SPAN_END:
      // case TABLE_HEADER_BEGIN:
      // case TABLE_SEPARATOR_BEGIN:
      // case TABLE_ROW_BEGIN:
      // case TABLE_ROW_END_NEWLINE:
      // case TABLE_CELL_END:
      // case TABLE_CAPTION_BEGIN:
      // case TABLE_CAPTION_END:
      // case LIST_MARKER_TASK_BEGIN:
      // case LIST_MARKER_DASH:
      // case LIST_MARKER_STAR:
      // case LIST_MARKER_PLUS:
      // case LIST_ITEM_CONTINUATION:
      // case LIST_ITEM_END:
      // case DIV_BEGIN:
      // case DIV_END:
      // case TABLE_CAPTION_BEGIN:
      // case TABLE_CAPTION_END:
      if (valid_symbols[i]) {
        printf("%s\n", token_type_s(i));
      }
      break;
    default:
      continue;
    }
  }
  printf("#\n");
}

static void dump_all_valid_symbols(const bool *valid_symbols) {
  if (valid_symbols[ERROR]) {
    printf("# In error recovery ALL SYMBOLS ARE VALID\n");
    return;
  }
  printf("# all valid_symbols:\n");
  for (int i = 0; i <= ERROR; ++i) {
    if (valid_symbols[i]) {
      printf("%s\n", token_type_s(i));
    }
  }
  printf("#\n");
}

#endif
