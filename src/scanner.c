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
  TABLE_HEADER_BEGIN,
  TABLE_SEPARATOR_BEGIN,
  TABLE_ROW_BEGIN,
  TABLE_ROW_END_NEWLINE,
  TABLE_CONTINUES,
  TABLE_BLANK_LINE,
  TABLE_CELL_END,
  TABLE_CAPTION_BEGIN,
  TABLE_CAPTION_END,
  BLOCK_ATTRIBUTE_BEGIN,
  COMMENT_END_MARKER,
  COMMENT_CLOSE,
  COMMENT_NEWLINE,
  BLOCK_ATTRIBUTE_END,
  BLOCK_QUOTE_LAZY_CONTINUATION,

  INLINE_COMMENT_BEGIN,

  VERBATIM_BEGIN,
  VERBATIM_END,
  RAW_INLINE_END,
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
  SPAN_OPEN_CHECK,
  ATTRIBUTE_OPEN_CHECK,
  LINE_START_CHECK,
  SQUARE_BRACKET_SPAN_TEXT_CLOSE,
  AUTOLINK_BEGIN,
  REFERENCE_LABEL,
  TEXT_BRACKET_CHECK,

  IN_FALLBACK,

  ERROR,
} TokenType;

// The different blocks in Djot that we track,
// in order to match or close them properly.
// Note that paragraphs are anonymous and aren't tracked.
typedef enum {
  BLOCK_QUOTE,
  CODE_BLOCK_BACKTICKS,
  CODE_BLOCK_TILDES,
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
  // The open item of the list below it on the stack. Between two items the list
  // is at the top.
  LIST_ITEM,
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
  // Can be indentation, or number of opening/ending symbols. A table row has 1
  // where the text that comes next is in no cell, see `CELL_UNENDED`, and 0
  // elsewhere. A list has none, as the item above it has the indentation.
  uint8_t data;
  // How much whitespace does a container take off each of its lines, in characters?
  // For an item and a footnote, that up to the end of its marker, without the space
  // after it, and for a div, that before its fence. It counts from what the
  // containers around it take off. A block quote takes off its marker instead, and
  // has 0, as the blocks that are no containers do.
  uint8_t strip;
} Block;

typedef enum {
  VERBATIM,
  EMPHASIS,
  EMPHASIS_BRACKETED,
  STRONG,
  STRONG_BRACKETED,
  SUPERSCRIPT,
  SUPERSCRIPT_BRACKETED,
  SUBSCRIPT,
  SUBSCRIPT_BRACKETED,
  HIGHLIGHTED,
  INSERT,
  DELETE,
  // Spans where the start token is managed by `grammar.js`
  // and the tokens specify the ending token ), }, or ]
  PARENS_SPAN,
  CURLY_BRACKET_SPAN,
  SQUARE_BRACKET_SPAN,
  // A `[` in text whose `]` is ahead. It's no element, but an element that begins
  // between the two ends before the `]` or not at all. An element around it may
  // end before the `]` where the scan ahead has misread the text.
  BRACKET_PAIR,
} InlineType;

// What kind of span we should parse.
typedef enum {
  // Only delimited by a single character, for example `[text]`.
  SpanSingle,
  // Only delimited by a curly bracketed tags, for example `{= highlight =}`.
  SpanBracketed,
  // Single, but no whitespace next to the tags.
  // For example `_emphasis_` (but not `_ emphasis _`).
  SpanSingleNoWhitespace,
} SpanType;

typedef struct {
  InlineType type;
  // Different types may use `data` differently.
  // Spans use it to count how many fallback symbols was returned after the
  // opening tag, or `SPAN_IS_DECIDED`.
  // Verbatim counts the number of open and closing ticks.
  uint8_t data;
} Inline;

// What does an opening marker such as `*` or `[` begin?
typedef enum {
  // Nothing, as an element around it ends first, or the paragraph does.
  OPENS_NOTHING,
  // A pair of brackets in text.
  OPENS_BRACKETS,
  // An element.
  OPENS_ELEMENT,
  // The scan ahead can't tell, because of markup that it doesn't read.
  OPENS_UNKNOWN,
} Opening;

// How many characters does a scan ahead pass before it's worth the time to keep what
// it finds out? Markers whose scans are shorter take a time that grows with their
// number alone.
#define LONG_SCAN 256

// How many opening markers can a scan ahead keep track of?
#define MAX_OPEN_MARKERS 512

// The `data` of a span whose end the scanner has found ahead. A marker in it that
// begins nothing says nothing about the span.
static const uint8_t SPAN_IS_DECIDED = UINT8_MAX;

// The `data` of a verbatim that no backticks end, at the end of its paragraph.
static const uint8_t VERBATIM_ENDS_WITH_PARAGRAPH = 0;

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
} LineStart;

// Which block would a line begin that stands by itself? This is what the open
// containers ask about the next line. The kinds that none of them tells apart,
// such as a heading and a list item, share `START_OTHER`.
typedef enum {
  START_BLANK,
  START_PARAGRAPH,
  START_BLOCK_QUOTE,
  START_OTHER,
  // The fence that closes an open div.
  START_DIV_END,
} BlockStart;

// Which row of a table is a line that begins with a `|`?
typedef enum {
  // The line is no row.
  ROW_NONE,
  // A `|` alone. Below another row it is a separator without cells, and it begins
  // no table.
  ROW_LONE_PIPE,
  ROW_SEPARATOR,
  ROW_PLAIN,
  // A plain row whose first cell doesn't end, as in "|`a|", see `CELL_UNENDED`.
  ROW_WITHOUT_CELLS,
} TableRow;

// What comes after a `|` of a table's row?
typedef enum {
  // Nothing but whitespace.
  CELL_NONE,
  CELL_PLAIN,
  // Only hyphens, with a colon before them, after them, or both. The whitespace
  // around them doesn't count, as in `| --- |`.
  CELL_SEPARATOR,
  // Text that the line ends, and not a `|`, as in the verbatim of "|a|`b|". It
  // belongs to the row, if the line is one, but to no cell.
  CELL_UNENDED,
} TableCell;

// What the scan of a line's first characters finds for the open blocks.
typedef struct {
  BlockStart start;
  // The number of colons of a fence that may close a div, and 0 for every other
  // line.
  uint8_t closing_colons;
  // The number of `#` of a heading, and 0 for every other line.
  uint8_t heading_level;
  // The marker of a list item, and `IGNORED` for every other line.
  TokenType list_marker;
  // The row of a table that the line is, and `ROW_NONE` for every other line.
  TableRow row;
  // Is the line a caption, if a table is above it? By itself it is a paragraph.
  bool is_caption;
  // Does the line still begin with a space when the containers have taken off their
  // whitespace? A tab is none.
  bool begins_with_space;
  // Is the marker's number a single letter? One such as `i` counts as a Roman
  // number, but it also continues an alphabetic list.
  bool one_letter;
} LineScan;

// What a scan ahead has passed.
typedef struct {
  // The last character.
  int32_t before;
  // The kinds of closing markers that it has come across, see `closer_bit`.
  uint8_t closers;
} Passed;

// The lexer of a scan ahead. It reads the parser's lexer, and can go back to
// the start of a line, or to the end of a verbatim.
//
// The open blocks look at the start of each line to say which of them take it,
// and they read a line such as `| *a* |` whole. The scan has to read the same
// characters after that, and the parser's lexer can't go back, so this one
// keeps them. It also keeps what may be the raw format of a verbatim.
//
// A scan ahead marks the end of no token and asks for no column, so this lexer
// has no functions for that.
typedef struct {
  TSLexer lexer;
  TSLexer *source;
  // The characters since the place that the scan may go back to.
  Array(int32_t) line;
  // Which of them comes next? If there is none, the next one is that of
  // `source`.
  uint32_t next;
  // Does it keep the characters that `source` passes?
  bool keeps_line;
  // Has the scan come to the end of the paragraph? What the lexer reads there
  // belongs to another block.
  bool at_end;
  // What it has passed, and what it had passed at the place to go back to.
  Passed passed;
  Passed kept;
} LookAhead;

typedef struct {
  // Open blocks is a stack of the blocks that haven't been closed.
  // Used to match closing markers or for implicitly closing blocks.
  Array(Block) open_blocks;

  // Open inline is a stack of non-closed inline elements.
  Array(Inline) open_inline;

  // How many of the innermost open blocks end before the current line? The token
  // that ends a line counts them for the next one, see `begin_line`.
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

  // Is nothing but whitespace on the current line, after the markers of the open
  // block quotes?
  bool blank_line;

  // Does the table above it go on? It does with a row, also with a `|` alone, with
  // its caption, and with a blank line above its caption.
  bool table_goes_on;

  // The kinds of closing markers that come nowhere in the rest of the paragraph,
  // see `closer_bit`.
  uint8_t closers_gone;

  // The kinds that a scan has found ahead in the paragraph. They may be behind by
  // now.
  uint8_t closers_ahead;

  // How many characters this scan has advanced past, after the line's
  // indentation. It isn't kept between scans.
  uint32_t advanced;

  // The lexer of a scan ahead, see `look_ahead`. It isn't kept between scans.
  LookAhead ahead;
} Scanner;

// Set when the previous scanner call emitted `NON_WHITESPACE_CHECK`.
// Used to differentiate between the single and double versions
// of emphasis and strong.
static const uint8_t STATE_AFTER_NON_WHITESPACE_CHECK = 1 << 3;

// Set within a single scan invocation when `consume_whitespace` at the line
// start advanced past at least one whitespace char. Functions that emit
// non-whitespace tokens (e.g. `VERBATIM_BEGIN`) check this and refuse so the
// internal lexer can emit `_whitespace1` for the leading indent first — the
// alternative is the emitted token spanning from the scan-start column (col 0)
// through the indent, swallowing it (e.g. `verbatim_marker_begin` covering
// `  \``). Cleared at the start of every dispatch — single-invocation lifetime.
static const uint8_t STATE_CONSUMED_INDENT_AT_SCAN_START = 1 << 4;

// Gates the block-attribute-trailing bridge so it can't fire after an ordinary
// `>` continuation. Cleared at the next line start.
static const uint8_t STATE_BLOCK_ATTRIBUTE_TRAILING = 1 << 7;

static BlockStart begin_line(Scanner *s, TSLexer *lexer, bool after_row);
static size_t count_blocks_taking_line(Scanner *s, TSLexer *lexer, size_t count,
                                       bool after_blank, size_t *marked,
                                       LineScan *line);
static bool mark_span_begin(Scanner *s, TSLexer *lexer,
                            const bool *valid_symbols, InlineType inline_type,
                            TokenType token);
static bool parse_block_quote(Scanner *s, TSLexer *lexer,
                              const bool *valid_symbols);
static bool scan_block_quote_marker(Scanner *s, TSLexer *lexer,
                                    bool *ending_newline);
static BlockStart scan_block_start(Scanner *s, TSLexer *lexer, uint8_t indent,
                                   LineScan *line);
static bool scan_next_line(Scanner *s, TSLexer *lexer);
static bool paragraph_goes_on(Scanner *s, TSLexer *lexer);
static bool scan_rest_is_blank(Scanner *s, TSLexer *lexer);
static bool check_inline_whitespace(TSLexer *lexer);
static bool scan_rest_of_thematic_break(Scanner *s, TSLexer *lexer);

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

// Show a scan ahead the character that comes next.
static void show_lookahead(LookAhead *ahead) {
  ahead->lexer.lookahead = ahead->next < ahead->line.size
                               ? *array_get(&ahead->line, ahead->next)
                               : ahead->source->lookahead;
}

// The characters that end an element, alone or before a `}`, have a bit each.
static uint8_t closer_bit(int32_t c) {
  switch (c) {
  case '*':
    return 1 << 0;
  case '_':
    return 1 << 1;
  case '^':
    return 1 << 2;
  case '~':
    return 1 << 3;
  case '=':
    return 1 << 4;
  case '+':
    return 1 << 5;
  case '-':
    return 1 << 6;
  case ']':
    return 1 << 7;
  default:
    return 0;
  }
}

// Note a character that the scan has passed if it may end an element, however the
// parser reads the text around it: also inside a verbatim or an address.
//
// Without a `}` after it, a `*`, a `_`, a `^`, or a `~` ends nothing after a space or
// after a `{`, and the other marks never do.
static void note_closer(Passed *passed, int32_t c, int32_t next) {
  // A scan skips a carriage return.
  if (c == '\r') {
    return;
  }
  uint8_t closer = closer_bit(c);
  if (closer) {
    bool may_be_braced = next == '}' || next == '\r';
    bool only_opens = passed->before == ' ' || passed->before == '\t' ||
                      passed->before == '\n' || passed->before == '{';
    bool needs_brace =
        c == '=' || c == '+' || c == '-' || (c != ']' && only_opens);
    if (may_be_braced || !needs_brace) {
      passed->closers |= closer;
    }
  }
  // A space or a `{` after a backslash is text.
  passed->before = passed->before == '\\' ? 0 : c;
}

static void advance_ahead(TSLexer *lexer, bool skip) {
  LookAhead *ahead = (LookAhead *)lexer;
  int32_t passed = lexer->lookahead;
  if (ahead->next < ahead->line.size) {
    ++ahead->next;
  } else {
    if (ahead->keeps_line && !ahead->source->eof(ahead->source)) {
      array_push(&ahead->line, ahead->source->lookahead);
      ++ahead->next;
    }
    ahead->source->advance(ahead->source, skip);
  }
  show_lookahead(ahead);
  note_closer(&ahead->passed, passed, lexer->lookahead);
}

static bool is_eof_ahead(const TSLexer *lexer) {
  const LookAhead *ahead = (const LookAhead *)lexer;
  return ahead->at_end || (ahead->next == ahead->line.size &&
                           ahead->source->eof(ahead->source));
}

// Begin a scan ahead where the lexer is, or go on with one. The parser's lexer moves
// with it, so the end of the token has to be marked before.
static TSLexer *look_ahead(Scanner *s, TSLexer *lexer) {
  LookAhead *ahead = &s->ahead;
  if (lexer == &ahead->lexer) {
    return lexer;
  }
  ahead->source = lexer;
  ahead->next = 0;
  ahead->keeps_line = false;
  ahead->at_end = false;
  ahead->passed = (Passed){0};
  array_clear(&ahead->line);
  show_lookahead(ahead);
  return &ahead->lexer;
}

// Keep the characters that a scan ahead reads from here on. Returns this place, for
// `go_back`.
static uint32_t keep_line(LookAhead *ahead) {
  if (ahead->next == ahead->line.size) {
    ahead->next = 0;
    array_clear(&ahead->line);
  }
  ahead->keeps_line = true;
  ahead->kept = ahead->passed;
  return ahead->next;
}

// Take a scan ahead back to a place that `keep_line` returned.
static void go_back(LookAhead *ahead, uint32_t place) {
  ahead->keeps_line = false;
  ahead->passed = ahead->kept;
  ahead->next = place;
  show_lookahead(ahead);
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

// Scan what has to follow a marker such as `#` or `1.`: whitespace, of which the
// marker takes in one character, or the end of the line.
static bool scan_marker_end(Scanner *s, TSLexer *lexer) {
  if (!is_whitespace_or_end_next(lexer)) {
    return false;
  }
  if (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
    advance(s, lexer);
  }
  return true;
}

// How the line begins whose first character is the lookahead.
static LineStart line_start_next(TSLexer *lexer) {
  return is_whitespace_or_end_next(lexer) ? LINE_BEGINS_WITH_WHITESPACE
                                          : LINE_BEGINS_WITH_TEXT;
}

// Record how the line begins that the next token is on.
static void set_line_start(Scanner *s, LineStart line_start) {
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

// Add to a column. Every column past the 8 bits is the last one, `UINT8_MAX`.
static uint8_t add_columns(uint8_t column, uint32_t count) {
  return count < (uint32_t)(UINT8_MAX - column) ? column + count : UINT8_MAX;
}

// Returns how many there are, or `UINT8_MAX` for more, so that a fence never
// counts as shorter than one that has fewer characters.
static uint8_t consume_chars(Scanner *s, TSLexer *lexer, char c) {
  uint8_t count = 0;
  while (lexer->lookahead == c) {
    advance(s, lexer);
    count = add_columns(count, 1);
  }
  return count;
}

// Skip at most `count` characters of whitespace, and return their columns.
static uint8_t consume_some_whitespace(Scanner *s, TSLexer *lexer,
                                       uint32_t count) {
  uint8_t indent = 0;
  for (; count > 0; --count) {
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

static uint8_t consume_whitespace(Scanner *s, TSLexer *lexer) {
  return consume_some_whitespace(s, lexer, UINT32_MAX);
}

static void push_block(Scanner *s, BlockType type, uint8_t data) {
  Block b = {type, data, 0};
  array_push(&s->open_blocks, b);
}

static void push_inline(Scanner *s, InlineType type, uint8_t data) {
  Inline e = {type, data};
  array_push(&s->open_inline, e);
}

// True when opening one more inline span would make the serialized state
// exceed the buffer (9 scalars + block count + 3 bytes per block + 2 per
// inline). Such depth can't be a valid document, so callers fall back to text.
static bool inline_stack_full(const Scanner *s) {
  size_t needed = 10 + 3 * s->open_blocks.size + 2 * (s->open_inline.size + 1);
  return needed > TREE_SITTER_SERIALIZATION_BUFFER_SIZE;
}

// May a container begin here? The state of the scanner has room for `UINT8_MAX`
// blocks. A container may take up two of them, a list and its item, and hold a few
// more that are no containers, such as a heading.
static bool may_begin_container(const Scanner *s) {
  return s->open_blocks.size < UINT8_MAX - 8;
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

// Is an element open? Drops the pairs of brackets that are open inside it, or at
// the end of the text.
static bool has_open_element(Scanner *s) {
  while (s->open_inline.size > 0 && peek_inline(s)->type == BRACKET_PAIR) {
    remove_inline(s);
  }
  return s->open_inline.size > 0;
}

// Is an element open? A pair of brackets in text is none.
static bool in_element(const Scanner *s) {
  for (size_t i = 0; i < s->open_inline.size; ++i) {
    if (array_get(&s->open_inline, i)->type != BRACKET_PAIR) {
      return true;
    }
  }
  return false;
}

// Forget what the scans ahead have found out about a paragraph, at its end.
static void forget_closers(Scanner *s) {
  s->closers_gone = 0;
  s->closers_ahead = 0;
}

static bool disallow_newline(Block *top) {
  return top && top->type == TABLE_ROW;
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

// How many block quotes are open? Each one's data is its level.
static uint8_t open_block_quotes(Scanner *s) {
  Block *innermost = find_block(s, BLOCK_QUOTE);
  return innermost ? innermost->data : 0;
}

// How much whitespace do the open blocks from the one at `from` on take off a line
// that has none of their `>`?
static uint8_t count_stripped(const Scanner *s, size_t from) {
  uint8_t stripped = 0;
  for (; from < s->open_blocks.size; ++from) {
    stripped = add_columns(stripped, array_get(&s->open_blocks, from)->strip);
  }
  return stripped;
}

// Open a container whose marker is at the column `s->indent`. It takes the
// whitespace before its marker off its lines, and `width` more.
static void push_container(Scanner *s, BlockType type, uint8_t data,
                           uint32_t width) {
  // The column counts from the innermost block quote.
  size_t from = s->open_blocks.size;
  while (from > 0 &&
         array_get(&s->open_blocks, from - 1)->type != BLOCK_QUOTE) {
    --from;
  }
  uint8_t stripped = count_stripped(s, from);
  uint8_t indent = s->indent > stripped ? s->indent - stripped : 0;
  push_block(s, type, data);
  peek_block(s)->strip = add_columns(indent, width);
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

// Emit the next token that ends the innermost open block, or the paragraph in it.
static bool close_innermost_block(Scanner *s, TSLexer *lexer,
                                  const bool *valid_symbols) {
  Block *top = peek_block(s);
  if (!top) {
    return false;
  }
  if (valid_symbols[CLOSE_PARAGRAPH]) {
    lexer->result_symbol = CLOSE_PARAGRAPH;
    return true;
  }

  TokenType end = BLOCK_CLOSE;
  if (top->type == LIST_ITEM) {
    end = LIST_ITEM_END;
  } else if (top->type == FOOTNOTE) {
    end = FOOTNOTE_END;
  } else if (top->type == TABLE_CAPTION) {
    end = TABLE_CAPTION_END;
  }
  if (valid_symbols[end]) {
    remove_block(s);
    lexer->result_symbol = end;
    return true;
  }
  // Comes after each block of an item or a footnote.
  if (valid_symbols[INDENTED_CONTENT_SPACER]) {
    lexer->result_symbol = INDENTED_CONTENT_SPACER;
    return true;
  }
  return false;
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

// Scan a name in an attribute, which may also have colons, as in `a:b`.
static bool scan_attribute_name(Scanner *s, TSLexer *lexer) {
  bool any_scanned = false;
  for (;;) {
    if (lexer->lookahead == ':') {
      advance(s, lexer);
    } else if (!scan_identifier(s, lexer)) {
      return any_scanned;
    }
    any_scanned = true;
  }
}

static bool parse_indented_content_spacer(Scanner *s, TSLexer *lexer,
                                          bool is_newline) {
  if (is_newline) {
    advance(s, lexer);
    lexer->mark_end(lexer);
    begin_line(s, lexer, false);
  }
  lexer->result_symbol = INDENTED_CONTENT_SPACER;
  return true;
}

// Go on with the item or the footnote at the top, whose last block has ended. Every
// open block that doesn't take the line has ended before this.
static bool parse_item_continuation(TSLexer *lexer, const bool *valid_symbols) {
  if (lexer->eof(lexer)) {
    return false;
  }
  if (valid_symbols[LIST_ITEM_CONTINUATION]) {
    lexer->result_symbol = LIST_ITEM_CONTINUATION;
  } else if (valid_symbols[FOOTNOTE_CONTINUATION]) {
    lexer->result_symbol = FOOTNOTE_CONTINUATION;
  } else {
    return false;
  }
  return true;
}

// Pass the rest of a line of a verbatim, up to its end or up to the backticks that
// end the verbatim, as the end of a token of its content.
//
// Each such token looks at the line below it. If the paragraph doesn't go on there,
// the verbatim ends with it, without backticks. A longer token would have to
// end where the lexer was before a look at a line, and the lexer can't go back.
static bool parse_verbatim_line(Scanner *s, TSLexer *lexer, Inline *verbatim) {
  lexer->result_symbol = VERBATIM_CONTENT;
  while (!lexer->eof(lexer) && lexer->lookahead != '\n') {
    if (lexer->lookahead == '`') {
      if (consume_chars(s, lexer, '`') == verbatim->data) {
        return true;
      }
    } else {
      advance(s, lexer);
    }
    lexer->mark_end(lexer);
  }
  advance(s, lexer);
  if (!paragraph_goes_on(s, lexer)) {
    verbatim->data = VERBATIM_ENDS_WITH_PARAGRAPH;
  }
  return true;
}

// Parse the content of a verbatim. Each line is a token, and the next one begins
// with the newline.
//
// In a block quote, the newline is a token by itself where the next line has a
// marker of the quote. The markers come next, and then the content of the line.
static bool parse_verbatim_content(Scanner *s, TSLexer *lexer,
                                   const bool *valid_symbols) {
  Inline *top = peek_inline(s);
  if (!top || top->type != VERBATIM) {
    return false;
  }
  // Only after a token of the content, which may be empty.
  if (valid_symbols[VERBATIM_END]) {
    if (top->data == VERBATIM_ENDS_WITH_PARAGRAPH || lexer->eof(lexer)) {
      remove_inline(s);
      lexer->result_symbol = VERBATIM_END;
      return true;
    }
    if (lexer->lookahead == '>' && valid_symbols[BLOCK_QUOTE_CONTINUATION]) {
      if (parse_block_quote(s, lexer, valid_symbols)) {
        return true;
      }
      // The scan above may have passed a `>` that is content, as in `>a`.
      lexer->mark_end(lexer);
    }
    if (lexer->lookahead == '\n') {
      advance(s, lexer);
      lexer->mark_end(lexer);
      if (open_block_quotes(s) > 0) {
        LineStart line_start = line_start_next(lexer);
        bool ending_newline = false;
        consume_whitespace(s, lexer);
        if (scan_block_quote_marker(s, lexer, &ending_newline)) {
          set_line_start(s, line_start);
          lexer->result_symbol = VERBATIM_CONTENT;
          return true;
        }
        // What the scan has passed is content of a line without a marker.
        lexer->mark_end(lexer);
      }
      // For backticks that begin the line and end the verbatim.
      set_line_start(s, LINE_BEGINS_WITH_TEXT);
    }
  }
  return parse_verbatim_line(s, lexer, top);
}

static bool is_code_block(const Block *block) {
  return block && (block->type == CODE_BLOCK_BACKTICKS ||
                   block->type == CODE_BLOCK_TILDES);
}

// Scan the rest of a line that begins with `length` backticks or tildes. Are they a
// fence that may begin a code block? Only one word may follow them, the info string,
// and it has no backtick. A line with other text is a paragraph.
static bool scan_code_fence(Scanner *s, TSLexer *lexer, uint8_t length) {
  if (length < 3) {
    return false;
  }
  consume_whitespace(s, lexer);
  while (!is_whitespace_or_end_next(lexer) && lexer->lookahead != '`') {
    // `advance` would skip a carriage return, which ends the word.
    lexer->advance(lexer, false);
  }
  return scan_rest_is_blank(s, lexer);
}

// End the open code block at a fence of the kind that began it, if the fence is at
// least as long and nothing follows it. Every other line is code.
static bool parse_code_block_end(Scanner *s, TSLexer *lexer,
                                 const bool *valid_symbols) {
  if (!valid_symbols[CODE_BLOCK_END] && !valid_symbols[BLOCK_CLOSE]) {
    return false;
  }
  // The marker of a block quote leaves the spaces after it to the code.
  consume_whitespace(s, lexer);
  Block *top = peek_block(s);
  char marker = top->type == CODE_BLOCK_TILDES ? '~' : '`';
  if (consume_chars(s, lexer, marker) < top->data ||
      !scan_rest_is_blank(s, lexer)) {
    return false;
  }
  if (!valid_symbols[CODE_BLOCK_END]) {
    // This token is empty. The one after it is the fence, and ends the block.
    lexer->result_symbol = BLOCK_CLOSE;
    return true;
  }
  remove_block(s);
  lexer->mark_end(lexer);
  lexer->result_symbol = CODE_BLOCK_END;
  return true;
}

// Scan the raw format that may follow the backticks that end a verbatim, as in
// "`<br>`{=html}". It has at least one character, and no whitespace or `{`, and
// the first `}` ends it. Any other `{=` is text or begins a highlight.
static bool scan_raw_format(Scanner *s, TSLexer *lexer) {
  if (lexer->lookahead != '{') {
    return false;
  }
  // `advance` would skip a carriage return, which is whitespace.
  lexer->advance(lexer, false);
  if (lexer->lookahead != '=') {
    return false;
  }
  lexer->advance(lexer, false);

  const Block *block = peek_block(s);
  const bool in_row = block && block->type == TABLE_ROW;
  bool is_empty = true;
  bool is_escaped = false;
  while (!is_whitespace_or_end_next(lexer) && lexer->lookahead != '{') {
    if (lexer->lookahead == '}') {
      advance(s, lexer);
      return !is_empty;
    }
    // The cell of a table ends first.
    if (in_row && lexer->lookahead == '|' && !is_escaped) {
      return false;
    }
    is_escaped = lexer->lookahead == '\\' && !is_escaped;
    is_empty = false;
    lexer->advance(lexer, false);
  }
  return false;
}

// Begin a code block at a fence of backticks or tildes. Backticks that are no fence
// begin or end a verbatim, and such tildes are text or mark a subscript.
static bool parse_code_block_begin_or_verbatim(Scanner *s, TSLexer *lexer,
                                               const bool *valid_symbols) {
  if (lexer->lookahead != '`' && lexer->lookahead != '~') {
    return false;
  }
  char marker = lexer->lookahead;
  bool may_be_verbatim = marker == '`' && (valid_symbols[VERBATIM_BEGIN] ||
                                           valid_symbols[VERBATIM_END]);
  if (!valid_symbols[CODE_BLOCK_BEGIN] && !may_be_verbatim) {
    return false;
  }

  uint8_t length = consume_chars(s, lexer, marker);
  // The scan of the fence looks ahead, and each token ends before that.
  lexer->mark_end(lexer);
  if (valid_symbols[CODE_BLOCK_BEGIN] && scan_code_fence(s, lexer, length)) {
    push_block(s, marker == '~' ? CODE_BLOCK_TILDES : CODE_BLOCK_BACKTICKS,
               length);
    lexer->result_symbol = CODE_BLOCK_BEGIN;
    return true;
  }

  // Verbatim is not allowed to consume indent spaces.
  if (!may_be_verbatim || (s->state & STATE_CONSUMED_INDENT_AT_SCAN_START)) {
    return false;
  }
  Inline *top = peek_inline(s);
  if (valid_symbols[VERBATIM_END] && top && top->type == VERBATIM) {
    // Right after the marker of a block quote, there may be other backticks than those
    // that end the verbatim. They're content.
    if (length != top->data) {
      return parse_verbatim_line(s, lexer, top);
    }
    remove_inline(s);
    lexer->result_symbol =
        scan_raw_format(s, lexer) ? RAW_INLINE_END : VERBATIM_END;
    return true;
  }
  if (valid_symbols[VERBATIM_BEGIN]) {
    push_inline(s, VERBATIM, length);
    lexer->result_symbol = VERBATIM_BEGIN;
    return true;
  }
  return false;
}

// Scan a `>` with a space, a tab, or a newline after it, or one that ends the file.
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
  if (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
    advance(s, lexer);
    return true;
  } else if (lexer->lookahead == '\n') {
    advance(s, lexer);
    *ending_newline = true;
    return true;
  } else {
    return lexer->eof(lexer);
  }
}

// May a block begin here? A code block takes its lines whole, and inside a
// paragraph only inline elements begin.
static bool may_begin_block(Scanner *s, const bool *valid_symbols) {
  return s->open_inline.size == 0 && !is_code_block(peek_block(s)) &&
         (valid_symbols[BLOCK_QUOTE_BEGIN] || !valid_symbols[VERBATIM_BEGIN]);
}

// Zero-width bridge to a block of an open block quote that has no `>` before it:
// a lazy line, or the content after a block attribute on its line. It's gated
// before a required element, so it can't loop.
static bool parse_block_quote_lazy_continuation(Scanner *s, TSLexer *lexer,
                                                const bool *valid_symbols) {
  if (!valid_symbols[BLOCK_QUOTE_LAZY_CONTINUATION] || lexer->eof(lexer) ||
      lexer->lookahead == '\n') {
    return false;
  }
  if (s->state & STATE_BLOCK_ATTRIBUTE_TRAILING) {
    if (!find_block(s, BLOCK_QUOTE)) {
      return false;
    }
    s->state &= ~STATE_BLOCK_ATTRIBUTE_TRAILING;
  } else {
    // After an error, the parser may be in a block quote that the scanner has closed.
    Block *top = peek_block(s);
    if (s->block_quote_level > 0 || !top || top->type != BLOCK_QUOTE) {
      return false;
    }
  }
  lexer->result_symbol = BLOCK_QUOTE_LAZY_CONTINUATION;
  return true;
}

// Parse the marker of a block quote.
//
// Nested quotes have a marker each, as in `> > `, and each marker is a token. The
// block quotes that don't take the line have ended before this, see `begin_line`.
// So a marker belongs to the next open one, and a marker after those begins a
// block quote.
static bool parse_block_quote(Scanner *s, TSLexer *lexer,
                              const bool *valid_symbols) {
  if (lexer->lookahead != '>') {
    return false;
  }
  uint8_t level = s->block_quote_level + 1;
  bool goes_on = level <= open_block_quotes(s);
  if (goes_on ? !valid_symbols[BLOCK_QUOTE_CONTINUATION] &&
                    !valid_symbols[TABLE_CONTINUES]
              : !valid_symbols[BLOCK_QUOTE_BEGIN] || !may_begin_container(s)) {
    return false;
  }

  bool ending_newline = false;
  if (!scan_block_quote_marker(s, lexer, &ending_newline)) {
    // Text such as `>a`, which is a lazy line of the open blocks.
    return goes_on &&
           (parse_item_continuation(lexer, valid_symbols) ||
            parse_block_quote_lazy_continuation(s, lexer, valid_symbols));
  }
  lexer->mark_end(lexer);
  if (!ending_newline) {
    s->indent = consume_whitespace(s, lexer);
    if (lexer->lookahead == '\n') {
      // The marker of an otherwise blank line takes in its newline, as `>\n`
      // does.
      advance(s, lexer);
      ending_newline = true;
      lexer->mark_end(lexer);
    } else if (may_begin_block(s, valid_symbols) ||
               (lexer->lookahead == '>' && level < open_block_quotes(s))) {
      // The marker takes in the spaces before a block, and before the marker of the
      // next open block quote, as in `>   > b`.
      lexer->mark_end(lexer);
    }
  }

  if (!goes_on) {
    push_block(s, BLOCK_QUOTE, level);
    lexer->result_symbol = BLOCK_QUOTE_BEGIN;
  } else if (valid_symbols[TABLE_CONTINUES] && s->table_goes_on) {
    lexer->result_symbol = TABLE_CONTINUES;
  } else if (valid_symbols[BLOCK_QUOTE_CONTINUATION]) {
    lexer->result_symbol = BLOCK_QUOTE_CONTINUATION;
  } else {
    return false;
  }
  if (ending_newline) {
    begin_line(s, lexer, false);
  } else {
    s->block_quote_level = level;
  }
  return true;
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

  // Every letter has to be a roman digit, as in `mix.` and not in `mint.`. Note that
  // we don't check if marker is a valid roman numeral.
  if (scanned_lower_roman > 0 && scanned_lower_roman == scanned_lower_alpha) {
    *res = LOWER_ROMAN;
    return true;
  }
  if (scanned_upper_roman > 0 && scanned_upper_roman == scanned_upper_alpha) {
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
    if (surrounding_parens) {
      return IGNORED;
    }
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

  return is_whitespace_or_end_next(lexer) ? res : IGNORED;
}

// Scans a task marker box, e.g. `[x] `, which may also end its line.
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
  return is_whitespace_or_end_next(lexer);
}

// May a list's item or a footnote begin here? At the last column that the scanner
// counts, it couldn't tell the item from one inside it, so the marker is text.
static bool may_begin_item(Scanner *s) {
  return s->indent < UINT8_MAX && may_begin_container(s);
}

// Begin an item of a list, whose marker takes up `width` columns, and the whitespace
// after it `spaces`. A list at the top is between two items, so the item continues
// it. Otherwise the item begins a list, which may be inside an open item.
//
// The marker of every container takes in all the whitespace after it, or a token
// right after the marker does. So the scans for the block that the rest of the line
// begins read its first mark, and `s->indent` is the column of that mark.
static void begin_item(Scanner *s, BlockType type, uint32_t width,
                       uint8_t spaces) {
  Block *top = peek_block(s);
  if (top && is_list(top->type)) {
    top->type = type;
  } else {
    push_block(s, type, 0);
  }
  // An item takes the lines that are indented more than its marker.
  push_container(s, LIST_ITEM, s->indent + 1, width);
  s->indent = add_columns(s->indent, width + spaces);
}

static bool handle_ordered_list_marker(Scanner *s, TSLexer *lexer,
                                       const bool *valid_symbols,
                                       TokenType marker) {
  if (marker != IGNORED && valid_symbols[marker] && may_begin_item(s)) {
    uint32_t width = s->advanced;
    begin_item(s, list_marker_to_block(marker), width,
               consume_whitespace(s, lexer));
    lexer->result_symbol = marker;
    lexer->mark_end(lexer);
    return true;
  } else {
    return false;
  }
}

// Scan the rest of a line from after its first `-` or `*`. The line is a thematic
// break if it has at least three of these marks, in any mix, and nothing else but
// whitespace.
static bool scan_rest_of_thematic_break(Scanner *s, TSLexer *lexer) {
  uint8_t marks = 1;
  for (;;) {
    consume_whitespace(s, lexer);
    if (lexer->lookahead != '-' && lexer->lookahead != '*') {
      return marks >= 3 && scan_rest_is_blank(s, lexer);
    }
    advance(s, lexer);
    marks = add_columns(marks, 1);
  }
}

// Either parse a list item marker (like '- ') or a thematic break
// (like '- - -'). A `thematic_break_type` of `IGNORED` is never valid.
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

  // A '- ' may open a list. A '-' may also end the file, but not its line.
  bool can_be_list_marker =
      (valid_symbols[marker_type] || valid_symbols[LIST_MARKER_TASK_BEGIN]) &&
      may_begin_item(s) && (lexer->lookahead == ' ' || lexer->eof(lexer));
  // The scans below look further ahead than the end of a list's marker.
  uint8_t spaces = consume_whitespace(s, lexer);
  lexer->mark_end(lexer);

  if (lexer->lookahead == '[') {
    // The box of a task has tokens of its own, and comes after a single space.
    if (can_be_list_marker && valid_symbols[LIST_MARKER_TASK_BEGIN] &&
        spaces == 1 && scan_task_list_marker(s, lexer)) {
      begin_item(s, LIST_TASK, 5, consume_whitespace(s, lexer));
      lexer->result_symbol = LIST_MARKER_TASK_BEGIN;
      return true;
    }
  } else if (valid_symbols[thematic_break_type] &&
             scan_rest_of_thematic_break(s, lexer)) {
    // A line such as '- - -' is no list.
    lexer->result_symbol = thematic_break_type;
    lexer->mark_end(lexer);
    return true;
  }

  if (can_be_list_marker && valid_symbols[marker_type]) {
    begin_item(s, list_type, 1, spaces);
    lexer->result_symbol = marker_type;
    return true;
  }
  return false;
}

// How many bytes does a character take up in UTF-8?
static uint32_t count_bytes(int32_t c) {
  return c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
}

// Scan a definition from after its `[` to after its `]:`. The label of a link or of a
// footnote ends at the first `]` of its line. It has no markup, so a `]` ends it after
// a backslash and between backticks too, and it may have a `[`.
//
// Returns how many bytes follow the `[`, or 0 if it begins no definition.
static uint32_t scan_definition_marker(Scanner *s, TSLexer *lexer) {
  uint32_t bytes = 0;
  if (lexer->lookahead == '^') {
    advance(s, lexer);
    ++bytes;
    // The label of a footnote isn't empty.
    if (lexer->lookahead == ']') {
      return 0;
    }
  }
  while (lexer->lookahead != ']') {
    if (lexer->lookahead == '\n' || lexer->eof(lexer)) {
      return 0;
    }
    bytes += count_bytes(lexer->lookahead);
    advance(s, lexer);
  }
  advance(s, lexer);
  if (lexer->lookahead != ':') {
    return 0;
  }
  // Nothing has to follow the colon.
  advance(s, lexer);
  return bytes + 2;
}

static bool parse_ref_def_begin(Scanner *s, TSLexer *lexer,
                                const bool *valid_symbols) {
  if (!valid_symbols[LINK_REF_DEF_MARK_BEGIN] ||
      scan_definition_marker(s, lexer) == 0) {
    return false;
  }

  push_block(s, LINK_REF_DEF, 0);
  lexer->result_symbol = LINK_REF_DEF_MARK_BEGIN;
  return true;
}

static bool parse_footnote_begin(Scanner *s, TSLexer *lexer,
                                 const bool *valid_symbols) {
  if (!valid_symbols[FOOTNOTE_MARK_BEGIN] || !may_begin_item(s)) {
    return false;
  }
  uint32_t bytes = scan_definition_marker(s, lexer);
  if (bytes == 0) {
    return false;
  }

  if (!valid_symbols[IN_FALLBACK]) {
    uint32_t width = 1 + bytes;
    push_container(s, FOOTNOTE, s->indent + 1, width);
    s->indent = add_columns(s->indent, width + consume_whitespace(s, lexer));
  }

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
  // Both markers are tokens that end before the bracket, so they take in only the
  // indentation of the line. They scan the line up to the colon for validity.

  if (!valid_symbols[FOOTNOTE_MARK_BEGIN] &&
      !valid_symbols[LINK_REF_DEF_MARK_BEGIN]) {
    return false;
  }

  // Scan initial `[^`. Not after what a scan above has skipped without a match,
  // as in an indented `[a]: b` between backticks.
  if (lexer->lookahead != '[' || s->advanced > 0) {
    return false;
  }
  lexer->mark_end(lexer);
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
  return parse_list_marker_or_thematic_break(s, lexer, valid_symbols, '+',
                                             LIST_MARKER_PLUS, LIST_PLUS,
                                             IGNORED);
}

// Scan what follows the colons of a div's fence: at most the name of a class. With
// other text the line is a paragraph, as in `:::a>`.
//
// `has_class` says if there is a name. Only a fence without one closes a div.
static bool scan_rest_of_div_fence(Scanner *s, TSLexer *lexer,
                                   bool *has_class) {
  consume_whitespace(s, lexer);
  *has_class = scan_attribute_name(s, lexer);
  return scan_rest_is_blank(s, lexer);
}

static bool parse_colon(Scanner *s, TSLexer *lexer, const bool *valid_symbols) {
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

  if (is_whitespace_or_end_next(lexer)) {
    // Found a `: ` or a `:` that ends its line, can only be a list.
    if (valid_symbols[LIST_MARKER_DEFINITION] && may_begin_item(s)) {
      begin_item(s, LIST_DEFINITION, 1, consume_whitespace(s, lexer));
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

  // The gate below comes before this token, and has scanned the rest of the line.
  if (valid_symbols[DIV_BEGIN]) {
    push_container(s, DIV, colons, 0);
    lexer->mark_end(lexer);
    lexer->result_symbol = DIV_BEGIN;
    return true;
  }

  bool has_class;
  if (!scan_rest_of_div_fence(s, lexer, &has_class)) {
    return false;
  }

  // The blocks inside the div that a fence closes have ended before the line, see
  // `begin_line`.
  Block *top = peek_block(s);
  bool can_close =
      !has_class && top && top->type == DIV && colons >= top->data;

  // Zero-width gate for an opener (top-level, or a nested fence with a class);
  // emitting it kills the close branch so a classed `:::` nests.
  if (valid_symbols[DIV_OPENER_CHECK] && !can_close && may_begin_container(s)) {
    lexer->result_symbol = DIV_OPENER_CHECK;
    return true;
  }

  // A fence with no matching open div never closes (it was an opener above).
  if (!can_close) {
    return false;
  }

  // Don't let inline escape block boundary.
  if (s->open_inline.size > 0) {
    return false;
  }

  // First the div ends, and then comes its fence. A div inside it that has just ended
  // could take the fence too, so remember that this one has ended.
  if (top->data > 0) {
    if (valid_symbols[BLOCK_CLOSE]) {
      top->data = 0;
      lexer->result_symbol = BLOCK_CLOSE;
      return true;
    }
  } else if (valid_symbols[DIV_END]) {
    remove_block(s);
    // Takes in the spaces after the colons, so `:::  ` still closes.
    lexer->mark_end(lexer);
    lexer->result_symbol = DIV_END;
    return true;
  }
  return false;
}

// Begin a heading, or close a section that the heading ends.
static bool parse_heading(Scanner *s, TSLexer *lexer,
                          const bool *valid_symbols) {
  if (!valid_symbols[HEADING_BEGIN]) {
    return false;
  }

  uint8_t hash_count = consume_chars(s, lexer, '#');
  if (hash_count == 0 || !scan_marker_end(s, lexer)) {
    return false;
  }

  // Sections are created on the root level (or nested inside other
  // sections). They should be closed when a header with the same or fewer
  // `#` is encountered, and then a new section should be started.
  Block *top = peek_block(s);
  if (!top || (top->type == SECTION && top->data < hash_count)) {
    push_block(s, SECTION, hash_count);
  } else if (top->type == SECTION) {
    // NOTE closing multiple nested sections requires us to re-scan the
    // heading when we return without saving our work.
    lexer->result_symbol = BLOCK_CLOSE;
    remove_block(s);
    return true;
  }

  // Note that headings don't contain other blocks, only inline.
  push_block(s, HEADING, hash_count);
  lexer->mark_end(lexer);
  lexer->result_symbol = HEADING_BEGIN;
  return true;
}

// Go on with the heading at the start of its next line. A heading that doesn't
// take the line has ended before this, see `begin_line`.
static bool parse_heading_continuation(Scanner *s, TSLexer *lexer,
                                       const bool *valid_symbols) {
  if (lexer->lookahead == '>') {
    // The marker of a block quote around the heading, or text as in `>a`.
    if (parse_block_quote(s, lexer, valid_symbols)) {
      return true;
    }
  } else if (consume_chars(s, lexer, '#') > 0 && scan_marker_end(s, lexer)) {
    // The line repeats the heading's marker. A `#` right before text is text.
    lexer->mark_end(lexer);
  }

  lexer->result_symbol = HEADING_CONTINUATION;
  return true;
}

// What a scan of a cell has to know of the text that it has passed.
typedef struct {
  // The number of backticks that began the open verbatim, or 0 if none is open.
  uint8_t ticks;
  // Does a backslash escape the next character? One in a verbatim escapes nothing.
  bool is_escaped;
} CellText;

// Pass a character of a cell, or all backticks that follow each other.
static void scan_cell_text(Scanner *s, TSLexer *lexer, CellText *text) {
  if (lexer->lookahead == '`' && !text->is_escaped) {
    uint8_t count = consume_chars(s, lexer, '`');
    if (text->ticks == 0) {
      text->ticks = count;
    } else if (text->ticks == count) {
      text->ticks = 0;
    }
    return;
  }
  text->is_escaped =
      lexer->lookahead == '\\' && text->ticks == 0 && !text->is_escaped;
  advance(s, lexer);
}

// Does a `|` that comes next end the cell? One in a verbatim or after a backslash
// doesn't.
static bool ends_cell(const TSLexer *lexer, const CellText *text) {
  return lexer->lookahead == '|' && text->ticks == 0 && !text->is_escaped;
}

// Scan from after a `|` to the next `|` that ends a cell, or to the end of the
// line.
//
// `ends_row` says if the line up to here is a row: if its last character, other
// than whitespace, is a `|` without a backslash right before it. The scan keeps
// it up to date. Whether that `|` ends a cell doesn't matter.
static TableCell scan_table_cell(Scanner *s, TSLexer *lexer, bool *ends_row) {
  if (scan_rest_is_blank(s, lexer)) {
    return CELL_NONE;
  }
  *ends_row = false;

  if (lexer->lookahead == ':') {
    advance(s, lexer);
  }
  bool is_separator = consume_chars(s, lexer, '-') > 0;
  if (is_separator && lexer->lookahead == ':') {
    advance(s, lexer);
  }
  consume_whitespace(s, lexer);
  is_separator &= lexer->lookahead == '|';

  CellText text = {0};
  bool after_backslash = false;
  while (lexer->lookahead != '\n' && !lexer->eof(lexer)) {
    if (lexer->lookahead == '|') {
      *ends_row = !after_backslash;
      if (ends_cell(lexer, &text)) {
        return is_separator ? CELL_SEPARATOR : CELL_PLAIN;
      }
    } else if (!check_inline_whitespace(lexer)) {
      *ends_row = false;
    }
    after_backslash = lexer->lookahead == '\\';
    scan_cell_text(s, lexer, &text);
  }
  return CELL_UNENDED;
}

// Scan a row of a table, from after its first `|` to the end of its line.
static TableRow scan_table_row(Scanner *s, TSLexer *lexer) {
  bool ends_row = true;
  bool any_cell = false;
  bool all_separators = true;
  TableCell cell = scan_table_cell(s, lexer, &ends_row);
  while (cell == CELL_PLAIN || cell == CELL_SEPARATOR) {
    any_cell = true;
    all_separators &= cell == CELL_SEPARATOR;
    advance(s, lexer);
    cell = scan_table_cell(s, lexer, &ends_row);
  }

  if (!ends_row) {
    return ROW_NONE;
  }
  if (cell == CELL_UNENDED) {
    return any_cell ? ROW_PLAIN : ROW_WITHOUT_CELLS;
  }
  if (!any_cell) {
    return ROW_LONE_PIPE;
  }
  return all_separators ? ROW_SEPARATOR : ROW_PLAIN;
}

static bool is_separator_row(TableRow row) {
  return row == ROW_SEPARATOR || row == ROW_LONE_PIPE;
}

// Is the line below a row a separator of the same table? The lexer is at the end of
// the row. The table goes on only if every open block takes that line.
static bool scan_separator_below(Scanner *s, TSLexer *lexer) {
  if (lexer->eof(lexer)) {
    return false;
  }
  advance(s, lexer);

  size_t open = s->open_blocks.size;
  size_t marked;
  LineScan line;
  return count_blocks_taking_line(s, lexer, open, false, &marked, &line) ==
             open &&
         is_separator_row(line.row);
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

  TableRow row = scan_table_row(s, lexer);
  // A `|` alone is a row only where a table goes on.
  if (row == ROW_NONE ||
      (row == ROW_LONE_PIPE && !valid_symbols[TABLE_CONTINUES])) {
    return false;
  }

  if (is_separator_row(row)) {
    lexer->result_symbol = TABLE_SEPARATOR_BEGIN;
  } else if (scan_separator_below(s, lexer)) {
    lexer->result_symbol = TABLE_HEADER_BEGIN;
  } else {
    lexer->result_symbol = TABLE_ROW_BEGIN;
  }
  push_block(s, TABLE_ROW, row == ROW_WITHOUT_CELLS);
  return true;
}

// Ends a table row at its newline, or at the end of a file that doesn't end
// with a newline. Spaces after the row's last cell are a part of the token, and
// so is text that is in no cell.
static bool parse_table_end_newline(Scanner *s, TSLexer *lexer) {
  Block *top = peek_block(s);
  if (!top || top->type != TABLE_ROW) {
    return false;
  }
  if (top->data) {
    while (lexer->lookahead != '\n' && !lexer->eof(lexer)) {
      advance(s, lexer);
    }
  } else if (!scan_rest_is_blank(s, lexer)) {
    return false;
  }

  remove_block(s);
  forget_closers(s);
  bool ends_line = lexer->lookahead == '\n';
  if (ends_line) {
    advance(s, lexer);
  }
  lexer->mark_end(lexer);
  if (ends_line) {
    begin_line(s, lexer, true);
  }
  lexer->result_symbol = TABLE_ROW_END_NEWLINE;
  return true;
}

// Parse a blank line above the caption of a table.
static bool parse_table_blank_line(Scanner *s, TSLexer *lexer) {
  if (!s->table_goes_on) {
    return false;
  }
  advance(s, lexer);
  lexer->mark_end(lexer);
  begin_line(s, lexer, false);
  lexer->result_symbol = TABLE_BLANK_LINE;
  return true;
}

static bool parse_table_cell_end(Scanner *s, TSLexer *lexer) {
  if (lexer->lookahead != '|') {
    return false;
  }
  // Can only close a cell (or row) if all inline spans have been closed.
  if (has_open_element(s)) {
    return false;
  }

  Block *top = peek_block(s);
  if (!top || top->type != TABLE_ROW) {
    return false;
  }

  advance(s, lexer); // Consumes the `|`
  lexer->result_symbol = TABLE_CELL_END;
  lexer->mark_end(lexer);
  bool ends_row;
  top->data = scan_table_cell(s, lexer, &ends_row) == CELL_UNENDED;
  return true;
}

// Parse the marker of a caption. The token that ends the last row has found out if
// the line is one, see `begin_line`.
static bool parse_table_caption_begin(Scanner *s, TSLexer *lexer) {
  if (lexer->lookahead != '^' || !s->table_goes_on) {
    return false;
  }

  advance(s, lexer);
  advance(s, lexer); // The space after the `^`
  lexer->mark_end(lexer);
  push_block(s, TABLE_CAPTION, 0);
  lexer->result_symbol = TABLE_CAPTION_BEGIN;
  return true;
}

// What `scan_attribute` finds out about an attribute besides its end.
typedef struct {
  // Is it an inline comment, which has the form `{% ... %}`?
  bool is_comment;
  // Is there nothing in it, as in `{}`?
  bool is_empty;
  // Has each later line the indentation that a block attribute asks for?
  bool is_aligned;
} AttributeScan;

// Scan past the end of a line in an attribute. Does the attribute go on there?
static bool scan_attribute_line_end(Scanner *s, TSLexer *lexer,
                                    const uint8_t *indent,
                                    AttributeScan *attribute) {
  if (!indent) {
    return scan_next_line(s, lexer);
  }
  advance(s, lexer);
  if (consume_whitespace(s, lexer) != *indent) {
    attribute->is_aligned = false;
  }
  // Can only have one newline in a row for a valid attribute.
  return lexer->lookahead != '\n';
}

// Scan one character of a comment or of a quoted value. Does the attribute go on
// after it?
static bool scan_attribute_text(Scanner *s, TSLexer *lexer,
                                const uint8_t *indent,
                                AttributeScan *attribute) {
  if (lexer->lookahead == '\n') {
    return scan_attribute_line_end(s, lexer, indent, attribute);
  }
  // A `|` ends the cell of a table that the attribute is in.
  const Block *block = peek_block(s);
  if (lexer->eof(lexer) ||
      (lexer->lookahead == '|' && block && block->type == TABLE_ROW)) {
    return false;
  }
  advance(s, lexer);
  return true;
}

// Scan a comment from its `%` to after its closing `%`, or up to the `}` of its
// attribute, which ends it too.
static bool scan_comment(Scanner *s, TSLexer *lexer, const uint8_t *indent,
                         AttributeScan *attribute) {
  advance(s, lexer);
  while (lexer->lookahead != '%' && lexer->lookahead != '}') {
    if (!scan_attribute_text(s, lexer, indent, attribute)) {
      return false;
    }
  }
  if (lexer->lookahead == '%') {
    advance(s, lexer);
  }
  return true;
}

// Scan a quoted value from its `"` to after its closing `"`. A backslash escapes
// the next character on the first line alone, and only an inline attribute may
// have more lines.
static bool scan_quoted_value(Scanner *s, TSLexer *lexer, const uint8_t *indent,
                              AttributeScan *attribute) {
  bool has_escapes = true;
  advance(s, lexer);
  while (lexer->lookahead != '"') {
    if (lexer->lookahead == '\n') {
      has_escapes = false;
      if (indent) {
        return false;
      }
    } else if (lexer->lookahead == '\\' && has_escapes) {
      advance(s, lexer);
      if (lexer->lookahead != '\n' && !lexer->eof(lexer)) {
        advance(s, lexer);
      }
      continue;
    }
    if (!scan_attribute_text(s, lexer, indent, attribute)) {
      return false;
    }
  }
  advance(s, lexer);
  return true;
}

// Scan an attribute or a comment from after its `{` up to its `}`, which isn't
// consumed. A later line of a block attribute has the indentation `indent`. An
// inline attribute has no `indent`, and may go on over the lines of its paragraph.
static bool scan_attribute(Scanner *s, TSLexer *lexer, const uint8_t *indent,
                           AttributeScan *attribute) {
  attribute->is_comment = lexer->lookahead == '%';
  attribute->is_empty = true;
  attribute->is_aligned = true;

  while (!lexer->eof(lexer)) {
    if (consume_whitespace(s, lexer) > 0) {
      attribute->is_comment = false;
    }
    if (lexer->lookahead == '}') {
      return true;
    }
    if (lexer->lookahead == '\n') {
      attribute->is_comment = false;
      if (!scan_attribute_line_end(s, lexer, indent, attribute)) {
        return false;
      }
      continue;
    }

    // An inline comment has nothing beside it.
    attribute->is_comment = attribute->is_comment && attribute->is_empty;
    attribute->is_empty = false;
    if (lexer->lookahead == '%') {
      if (!scan_comment(s, lexer, indent, attribute)) {
        return false;
      }
      continue;
    }
    if (lexer->lookahead == '.' || lexer->lookahead == '#') {
      advance(s, lexer);
    } else {
      if (!scan_attribute_name(s, lexer) || lexer->lookahead != '=') {
        return false;
      }
      advance(s, lexer);
      if (lexer->lookahead == '"') {
        if (!scan_quoted_value(s, lexer, indent, attribute)) {
          return false;
        }
        continue;
      }
    }
    // The name of a class or an identifier, or a value, ends at a space.
    if (!scan_attribute_name(s, lexer) ||
        !(lexer->lookahead == '}' || is_whitespace_or_end_next(lexer))) {
      return false;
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

  // An inline attribute ends with its paragraph, which only a scan ahead can see.
  bool is_block = valid_symbols[BLOCK_ATTRIBUTE_BEGIN];
  AttributeScan attribute;
  if (!scan_attribute(s, is_block ? lexer : look_ahead(s, lexer),
                      is_block ? &indent : NULL, &attribute)) {
    return false;
  }
  if (attribute.is_comment && valid_symbols[INLINE_COMMENT_BEGIN]) {
    lexer->result_symbol = INLINE_COMMENT_BEGIN;
    return true;
  }
  if (attribute.is_aligned && valid_symbols[BLOCK_ATTRIBUTE_BEGIN]) {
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
// The scan also skips the space or the tab after a `>`.
static BlockStart scan_block_start(Scanner *s, TSLexer *lexer, uint8_t indent,
                                   LineScan *line) {
  line->closing_colons = 0;
  line->heading_level = 0;
  line->list_marker = IGNORED;
  line->row = ROW_NONE;
  line->is_caption = false;
  line->one_letter = false;
  if (lexer->lookahead == '\n' || lexer->eof(lexer)) {
    return START_BLANK;
  }

  bool found = false;
  switch (lexer->lookahead) {
  case '>':
    advance(s, lexer);
    if (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
      advance(s, lexer);
      return START_BLOCK_QUOTE;
    }
    return lexer->lookahead == '\n' || lexer->eof(lexer) ? START_BLOCK_QUOTE
                                                         : START_PARAGRAPH;
  case '#': {
    uint8_t hashes = consume_chars(s, lexer, '#');
    found = is_whitespace_or_end_next(lexer);
    if (found) {
      line->heading_level = hashes;
    }
    break;
  }
  case ':': {
    uint8_t colons = consume_chars(s, lexer, ':');
    if (colons == 1) {
      found = is_whitespace_or_end_next(lexer);
      if (found) {
        line->list_marker = LIST_MARKER_DEFINITION;
      }
      break;
    }
    if (colons < 3) {
      return START_PARAGRAPH;
    }
    bool has_class;
    found = scan_rest_of_div_fence(s, lexer, &has_class);
    if (found && !has_class) {
      line->closing_colons = colons;
    }
    break;
  }
  case '`':
  case '~':
    found = scan_code_fence(s, lexer,
                            consume_chars(s, lexer, lexer->lookahead));
    break;
  case '-':
  case '*':
  case '+': {
    // The marker of a list, or a thematic break.
    char marker = lexer->lookahead;
    advance(s, lexer);
    if (lexer->lookahead == ' ' || lexer->eof(lexer)) {
      found = true;
      line->list_marker = marker == '-'   ? LIST_MARKER_DASH
                          : marker == '*' ? LIST_MARKER_STAR
                                          : LIST_MARKER_PLUS;
      advance(s, lexer);
      if (lexer->lookahead == '[') {
        if (scan_task_list_marker(s, lexer)) {
          line->list_marker = LIST_MARKER_TASK_BEGIN;
        }
        break;
      }
    }
    if (marker != '+' && scan_rest_of_thematic_break(s, lexer)) {
      found = true;
      line->list_marker = IGNORED;
    }
    break;
  }
  case '|':
    advance(s, lexer);
    line->row = scan_table_row(s, lexer);
    found = line->row != ROW_NONE && line->row != ROW_LONE_PIPE;
    break;
  case '^':
    // A `^` with nothing after it on its line is no caption.
    advance(s, lexer);
    line->is_caption =
        lexer->lookahead == ' ' && !scan_rest_is_blank(s, lexer);
    return START_PARAGRAPH;
  case '[':
    advance(s, lexer);
    found = scan_definition_marker(s, lexer) > 0;
    break;
  case '{': {
    // Text may follow a block attribute, but such a line is a paragraph.
    advance(s, lexer);
    uint8_t attribute_indent = add_columns(indent, 1);
    AttributeScan attribute;
    if (scan_attribute(s, lexer, &attribute_indent, &attribute) &&
        attribute.is_aligned) {
      advance(s, lexer);
      found = scan_rest_is_blank(s, lexer);
    }
    break;
  }
  default: {
    uint32_t begin = s->advanced;
    uint32_t parens = lexer->lookahead == '(';
    line->list_marker = scan_ordered_list_marker_token_type(s, lexer);
    line->one_letter = s->advanced - begin == 2 + parens;
    if (!is_whitespace_or_end_next(lexer)) {
      line->list_marker = IGNORED;
    }
    found = line->list_marker != IGNORED;
    break;
  }
  }
  return found ? START_OTHER : START_PARAGRAPH;
}

static bool is_container(BlockType type) {
  return type == BLOCK_QUOTE || type == DIV || type == FOOTNOTE ||
         type == LIST_ITEM;
}

// Does the line begin the next item of the list?
static bool continues_list(const Block *list, const LineScan *line) {
  if (line->list_marker == IGNORED) {
    return false;
  }
  BlockType type = list_marker_to_block(line->list_marker);
  // The two Roman types follow the two alphabetic ones of the same delimiter.
  return type == list->type || (line->one_letter && is_alpha_list(list->type) &&
                                type == list->type + 2);
}

// Skip the whitespace that a line begins with, or that follows the `>` before the
// open block at `from`, and return its columns.
static uint8_t consume_line_indent(Scanner *s, TSLexer *lexer, size_t from,
                                   LineScan *line) {
  uint8_t indent = consume_some_whitespace(s, lexer, count_stripped(s, from));
  line->begins_with_space = lexer->lookahead == ' ';
  return add_columns(indent, consume_whitespace(s, lexer));
}

// How many of the outermost `count` open blocks take the line that the lexer is at?
//
// The containers are asked outermost first. Each one that takes the line passes the
// rest of it inward, and one that doesn't ends, with every block inside it:
//
// - A block quote takes a line with a `>`, and strips the marker.
// - A list item or a footnote takes a line with more indentation than its marker,
//   and a blank line.
// - A div takes every line. The fence that closes it is a part of it, and ends the
//   blocks inside it. A div doesn't see a fence in a code block.
// - Each of them also takes a line without all that, if the line would by itself be
//   a paragraph. This is Djot's lazy continuation. But an item or a footnote that
//   has just taken a blank line doesn't, which `after_blank` says.
//
// If an item ends, its list goes on only with a line that begins an item of the same
// type.
//
// The address of a link reference definition takes every line that begins with a
// space and isn't blank, also one that would begin another block. The caption of a
// table takes every line that isn't blank.
//
// `marked` gets the number of blocks up to the innermost quote whose marker the line
// has, and `line` says what comes after the markers.
static size_t count_blocks_taking_line(Scanner *s, TSLexer *lexer, size_t count,
                                       bool after_blank, size_t *marked,
                                       LineScan *line) {
  *marked = 0;
  uint8_t indent = consume_line_indent(s, lexer, 0, line);
  // An item around an open block quote hasn't taken a blank line: it had the `>`.
  size_t quotes = 0;
  bool any_container = false;
  for (size_t i = 0; i < count; ++i) {
    BlockType type = array_get(&s->open_blocks, i)->type;
    any_container |= is_container(type) || type == HEADING;
    if (type == BLOCK_QUOTE) {
      quotes = i + 1;
    }
  }
  // A row of a table asks for the next one and for a caption, also where no
  // container is open.
  if (any_container || lexer->lookahead == '|' || lexer->lookahead == '^') {
    line->start = scan_block_start(s, lexer, indent, line);
  } else {
    line->start = lexer->lookahead == '\n' || lexer->eof(lexer)
                      ? START_BLANK
                      : START_PARAGRAPH;
    line->row = ROW_NONE;
    line->is_caption = false;
  }
  bool in_code = count == s->open_blocks.size && is_code_block(peek_block(s));

  for (size_t i = 0; i < count; ++i) {
    Block *b = array_get(&s->open_blocks, i);
    bool lazy = line->start == START_PARAGRAPH && !(after_blank && quotes <= i);
    switch (b->type) {
    case BLOCK_QUOTE:
      if (line->start == START_BLOCK_QUOTE) {
        *marked = i + 1;
        indent = consume_line_indent(s, lexer, i + 1, line);
        line->start = scan_block_start(s, lexer, indent, line);
      } else if (line->start != START_PARAGRAPH) {
        return i;
      }
      break;
    case DIV:
      if (line->closing_colons >= b->data && !(in_code && quotes <= i)) {
        line->start = START_DIV_END;
        return i + 1;
      }
      break;
    case LIST_ITEM:
    case FOOTNOTE:
      if (line->start != START_BLANK && indent < b->data && !lazy) {
        return b->type == LIST_ITEM && !continues_list(b - 1, line) ? i - 1 : i;
      }
      break;
    case TABLE_CAPTION:
      if (line->start == START_BLANK) {
        return i;
      }
      break;
    case HEADING:
      // A heading takes only a line that would by itself be a paragraph, or a
      // heading of the same level.
      if (line->start != START_PARAGRAPH && line->heading_level != b->data) {
        return i;
      }
      break;
    case LINK_REF_DEF:
      if (line->start == START_BLANK || !line->begins_with_space) {
        return i;
      }
      break;
    default:
      break;
    }
  }
  return count;
}

// Does the paragraph go on at the line that the lexer is at? It ends at a blank
// line, and where a block around it ends.
static bool paragraph_goes_on(Scanner *s, TSLexer *lexer) {
  if (disallow_newline(peek_block(s))) {
    return false;
  }
  size_t open = s->open_blocks.size;
  size_t marked;
  LineScan line;
  return count_blocks_taking_line(s, lexer, open, s->blank_line, &marked,
                                  &line) == open &&
         line.start != START_BLANK && line.start != START_DIV_END;
}

// Is a list item or a footnote among these open blocks?
static bool has_open_item(Scanner *s, size_t from, size_t to) {
  for (; from < to; ++from) {
    BlockType type = array_get(&s->open_blocks, from)->type;
    if (type == LIST_ITEM || type == FOOTNOTE) {
      return true;
    }
  }
  return false;
}

// Begin the next line, after a token that ends one: record how the line begins, and
// count the open blocks that end before it in `blocks_to_close`. The scans at the
// start of the line then close them, see `close_innermost_block`.
//
// Record too if a table goes on at the line. Only the token that ends a row asks for
// this, with `after_row`. It looks past the blank lines below the table for its
// caption, and the tokens of those lines then keep what it found.
//
// This looks ahead, so `mark_end` has to mark the end of the token before it.
//
// Returns which block the line begins inside the blocks that take it.
static BlockStart begin_line(Scanner *s, TSLexer *lexer, bool after_row) {
  set_line_start(s, line_start_next(lexer));
  s->block_quote_level = 0;

  size_t open = s->open_blocks.size;
  bool after_blank = s->blank_line;
  size_t marked;
  LineScan line;
  size_t kept =
      count_blocks_taking_line(s, lexer, open, after_blank, &marked, &line);
  BlockStart start = line.start;
  s->blank_line = start == START_BLANK;
  s->table_goes_on = after_row ? line.row != ROW_NONE && kept == open
                               : s->table_goes_on && after_blank;

  // An item can't end between the markers of a line and its end, as after the `>`
  // here:
  //
  //   > - a
  //   >
  //   > b
  //
  // So if nothing follows the markers, the next line with more decides if the items
  // in the block quote end before the markers. The first blank line of several
  // decides that for all of them.
  if (marked > 0 && !(after_blank && kept == open)) {
    size_t next_marked;
    while (line.start == START_BLANK && has_open_item(s, marked, kept)) {
      if (lexer->eof(lexer)) {
        kept = marked;
      } else {
        advance(s, lexer);
        kept = count_blocks_taking_line(s, lexer, kept, true, &next_marked,
                                        &line);
      }
    }
    // The block quotes take their markers, even if they end on the next line.
    if (kept < marked) {
      kept = marked;
    }
  }
  s->blocks_to_close = open - kept;

  if (after_row) {
    while (line.start == START_BLANK && kept == open && !lexer->eof(lexer)) {
      advance(s, lexer);
      kept = count_blocks_taking_line(s, lexer, open, true, &marked, &line);
    }
    s->table_goes_on |= line.is_caption && kept == open;
  }
  return start;
}

// `blankline` should be true if the newline ends a line
// with nothing but whitespace.
static bool parse_newline(Scanner *s, TSLexer *lexer, const bool *valid_symbols,
                          bool blankline) {
  if (valid_symbols[TABLE_ROW_END_NEWLINE] &&
      parse_table_end_newline(s, lexer)) {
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
  BlockStart start = begin_line(s, lexer, false);

  // In Djot no other block interrupts a paragraph. A line ends it only if the line
  // is blank, or if a block around the paragraph ends at the line. Where a plain
  // newline may come there is no paragraph yet, as after the marker of a list item
  // whose first line is empty. The next line then begins a block of its own.
  //
  // A heading has a token of its own for the lines that continue it, except
  // inside an element.
  bool continues_paragraph =
      !blankline && s->blocks_to_close == 0 && start != START_BLANK &&
      start != START_DIV_END && !valid_symbols[NEWLINE] &&
      !(top && top->type == HEADING && !in_element(s));

  // Prefer NEWLINE_INLINE for newlines in inline context.
  // When they're no longer accepted, this marks the end of a paragraph
  // and a regular NEWLINE (or EOF_OR_NEWLINE) can be emitted.
  if (valid_symbols[NEWLINE_INLINE] && continues_paragraph) {
    lexer->result_symbol = NEWLINE_INLINE;
    return true;
  }

  // Only allow `NEWLINE_INLINE` style of newlines with open inline elements.
  if (has_open_element(s)) {
    return false;
  }
  forget_closers(s);

  // We need to handle NEWLINE in the external scanner for our
  // changes to the Scanner state to be saved, see `begin_line`.
  if (valid_symbols[NEWLINE]) {
    lexer->result_symbol = NEWLINE;
    return true;
  }

  if (valid_symbols[EOF_OR_NEWLINE]) {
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
    begin_line(s, lexer, false);
  } else if (lexer->eof(lexer)) {
    lexer->mark_end(lexer);
  } else {
    // Keep the mid-line column as indent so trailing content isn't seen as a
    // dedent that closes the list/quote.
    s->indent = column;
    s->state |= STATE_BLOCK_ATTRIBUTE_TRAILING;
    s->blocks_to_close = 0;
  }
  lexer->result_symbol = BLOCK_ATTRIBUTE_END;
  return true;
}

static bool parse_comment_newline(Scanner *s, TSLexer *lexer) {
  advance(s, lexer);
  lexer->mark_end(lexer);
  set_line_start(s, line_start_next(lexer));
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
    return SpanSingleNoWhitespace;
  case EMPHASIS_BRACKETED:
  case STRONG_BRACKETED:
  case SUPERSCRIPT_BRACKETED:
  case SUBSCRIPT_BRACKETED:
  case HIGHLIGHTED:
  case INSERT:
  case DELETE:
    return SpanBracketed;
  case PARENS_SPAN:
  case CURLY_BRACKET_SPAN:
  case SQUARE_BRACKET_SPAN:
  case BRACKET_PAIR:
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
  case SUPERSCRIPT_BRACKETED:
    return SUPERSCRIPT_MARK_BEGIN;
  case SUBSCRIPT:
  case SUBSCRIPT_BRACKETED:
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
  case SUPERSCRIPT_BRACKETED:
    return SUPERSCRIPT_END;
  case SUBSCRIPT:
  case SUBSCRIPT_BRACKETED:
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
  case SUPERSCRIPT_BRACKETED:
    return '^';
  case SUBSCRIPT:
  case SUBSCRIPT_BRACKETED:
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
  case BRACKET_PAIR:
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
  if (type == SUPERSCRIPT_BRACKETED) {
    return SUPERSCRIPT;
  }
  if (type == SUBSCRIPT_BRACKETED) {
    return SUBSCRIPT;
  }
  return type;
}

static InlineType bracketed_type(InlineType type) {
  switch (type) {
  case EMPHASIS:
    return EMPHASIS_BRACKETED;
  case STRONG:
    return STRONG_BRACKETED;
  case SUPERSCRIPT:
    return SUPERSCRIPT_BRACKETED;
  case SUBSCRIPT:
    return SUBSCRIPT_BRACKETED;
  default:
    return type;
  }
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

// Scan the marker that ends an element, such as `_` for `_a_` and `_}` for
// `{_a_}`.
static bool scan_span_end_marker(Scanner *s, TSLexer *lexer, InlineType type) {
  char marker = inline_marker(type);

  switch (inline_span_type(type)) {
  case SpanSingle:
    return scan_single_span_end(s, lexer, marker);
  case SpanBracketed:
    // The content of a span that also has a single form has no space at its end.
    // The token takes that space in, so it may become a `  _}`.
    if (inline_type_family(type) != type) {
      consume_whitespace(s, lexer);
    }
    return scan_bracketed_span_end(s, lexer, marker);
  case SpanSingleNoWhitespace:
    // ` _` ends nothing, and `_}` only ends what `{_` began.
    return scan_single_span_end(s, lexer, marker) && lexer->lookahead != '}';
  default:
    return false;
  }
}

// Scan ahead past the end of a line. Does the paragraph go on at the next one?
// The scan then reads that line from its start, with the markers of block
// quotes. It passes over them as over text, since they begin and end no element.
static bool scan_next_line(Scanner *s, TSLexer *lexer) {
  advance(s, lexer);
  uint32_t line_start = keep_line(&s->ahead);
  bool goes_on = paragraph_goes_on(s, lexer);
  go_back(&s->ahead, line_start);
  s->ahead.at_end = !goes_on;
  return goes_on;
}

// Which closing marker ends an open element? A marker that needs a `}` after it,
// as in `*}`, has this bit.
static const uint8_t BRACED = 1 << 7;
// The `]` of a link's label. Unlike the `]` of a link's text, no `(` or `[` goes
// on with the link after it.
static const uint8_t LABEL_END = 0;

static uint8_t closing_marker(InlineType type) {
  uint8_t marker = inline_marker(type);
  return inline_span_type(type) == SpanBracketed ? marker | BRACED : marker;
}

// Does the character begin a span after a `{`, and end it before a `}`?
static bool is_span_marker(int32_t c) {
  return c == '*' || c == '_' || c == '^' || c == '~' || c == '=' ||
         c == '+' || c == '-';
}

// The number of open markers up to the innermost that `closer` ends, or 0.
static size_t find_opening(const uint8_t *open, size_t count, uint8_t closer) {
  while (count > 0 && open[count - 1] != closer) {
    --count;
  }
  return count;
}

// Scan the content of a verbatim that began with `ticks` backticks, and the
// backticks that end it. Returns false if the paragraph ends first.
static bool scan_verbatim_end(Scanner *s, TSLexer *lexer, uint8_t ticks) {
  while (!lexer->eof(lexer)) {
    if (lexer->lookahead == '`') {
      if (consume_chars(s, lexer, '`') == ticks) {
        return true;
      }
    } else if (lexer->lookahead == '\n') {
      if (!scan_next_line(s, lexer)) {
        return false;
      }
    } else {
      advance(s, lexer);
    }
  }
  return false;
}

// Pass the raw format after a verbatim. The scan goes back if there is none, as the
// text after the `{=` may have markers.
static void pass_raw_format(Scanner *s, TSLexer *lexer) {
  uint32_t verbatim_end = keep_line(&s->ahead);
  if (scan_raw_format(s, lexer)) {
    s->ahead.keeps_line = false;
  } else {
    go_back(&s->ahead, verbatim_end);
  }
}

// Scan the label of a reference to a footnote, from after its `[^` to before its `]`.
// The label ends at the first `]` of its line. It has no markup, so a `]` ends it
// after a backslash and between backticks too. Returns false if the `[^` is text: a
// label isn't empty and has no `[`, and a `^}` is one mark.
//
// In a row of a table, the label is in one cell. The scan of the row takes backticks
// in it for a verbatim, which may go on after the `]`. Then the `[^` is text too.
static bool scan_reference_label(Scanner *s, TSLexer *lexer) {
  if (lexer->lookahead == ']' || lexer->lookahead == '}') {
    return false;
  }
  const Block *block = peek_block(s);
  const bool in_row = block && block->type == TABLE_ROW;
  CellText text = {0};
  while (lexer->lookahead != ']') {
    if (lexer->lookahead == '[' || lexer->lookahead == '\n' ||
        lexer->eof(lexer) || (in_row && ends_cell(lexer, &text))) {
      return false;
    }
    scan_cell_text(s, lexer, &text);
  }
  return !in_row || text.ticks == 0;
}

// Do the brackets that the scanner has just passed begin a span? An attribute that
// isn't empty has to follow, and one that is empty may come before it.
static bool scan_span_attribute(Scanner *s, TSLexer *lexer) {
  while (lexer->lookahead == '{') {
    advance(s, lexer);
    AttributeScan attribute;
    // A `{-` or a `{_` begins no attribute, though a name may begin with either.
    if (is_span_marker(lexer->lookahead) ||
        !scan_attribute(s, lexer, NULL, &attribute)) {
      return false;
    }
    if (!attribute.is_empty) {
      return true;
    }
    advance(s, lexer);
  }
  return false;
}

// What does the marker begin that the scanner has just passed?
//
// It's the first marker that can end an open element that does so, and each one
// that is open inside that element is text then. So in `*a [*](y)` the `[` begins
// no link, and in `[a *b](y)*` the first `*` begins no strong. A closing marker
// belongs to the innermost opening one of its kind: `*a [b *c*](y)*` has a strong
// in a link in a strong.
//
// The brackets of a link or a span need an answer. For them, the scan reads markup
// that it doesn't know as text.
static Opening scan_opening(Scanner *s, TSLexer *lexer, InlineType type,
                            bool is_image) {
  lexer = look_ahead(s, lexer);
  const bool is_bracket = type == SQUARE_BRACKET_SPAN;
  const Opening unknown = is_bracket ? OPENS_NOTHING : OPENS_UNKNOWN;
  // What the marker begins if it begins no element.
  Opening text = OPENS_NOTHING;
  // The closing markers of what is open, the innermost last.
  uint8_t open[MAX_OPEN_MARKERS];
  const size_t outer = s->open_inline.size;
  if (outer >= MAX_OPEN_MARKERS) {
    return unknown;
  }
  for (size_t i = 0; i < outer; ++i) {
    open[i] = closing_marker(array_get(&s->open_inline, i)->type);
  }
  open[outer] = closing_marker(type);
  size_t count = outer + 1;

  const Block *block = peek_block(s);
  const bool in_row = block && block->type == TABLE_ROW;
  // Only a space, and an opening marker, may not come right before the marker
  // that ends an element such as a strong.
  bool after_space = false;
  bool after_opening = true;
  // Is it after a `:` that may begin a symbol, such as `:a_b:`?
  bool after_colon = false;
  // The content of a span that also has a single form ends with no space and no
  // line end, so the grammar has no `{* *}`. Is only that since its last character?
  const bool is_trimmed = inline_type_family(type) != type;
  bool is_blank = is_trimmed;

  // A marker before a `}` is no opening one.
  if (!is_bracket && !(open[outer] & BRACED) && lexer->lookahead == '}') {
    return OPENS_NOTHING;
  }

  while (!lexer->eof(lexer)) {
    if (count == MAX_OPEN_MARKERS) {
      return unknown;
    }
    const int32_t c = lexer->lookahead;
    const bool blank_before = is_blank;
    const bool space_before = after_space;
    const bool opening_before = after_opening;
    after_space = c == ' ' || c == '\t' || c == '\n';
    after_opening = false;
    is_blank = is_trimmed && after_space && (is_blank || c == '\n');
    after_colon = after_colon && (c == '_' || c == '-' || is_ascii_alnum(c));

    // The closing marker, and the number of open markers up to the one it ends.
    uint8_t closer = 0;
    size_t opening = 0;
    switch (c) {
    case '\n':
      if (!scan_next_line(s, lexer)) {
        return text;
      }
      continue;
    case '`':
      if (!scan_verbatim_end(s, lexer, consume_chars(s, lexer, '`'))) {
        return text;
      }
      pass_raw_format(s, lexer);
      continue;
    case '|':
      if (in_row) {
        return text;
      }
      advance(s, lexer);
      continue;
    case '\\':
      advance(s, lexer);
      if (!lexer->eof(lexer) && lexer->lookahead != '\n') {
        after_space = lexer->lookahead == ' ' || lexer->lookahead == '\t';
        advance(s, lexer);
      }
      continue;
    case ':':
      after_colon = true;
      advance(s, lexer);
      continue;
    case '<':
      // It may begin an autolink.
      if (!is_bracket) {
        return unknown;
      }
      advance(s, lexer);
      continue;
    case '{':
      advance(s, lexer);
      if (is_span_marker(lexer->lookahead)) {
        open[count++] = lexer->lookahead | BRACED;
        after_opening = true;
        advance(s, lexer);
      } else if (!is_bracket) {
        // It may begin an attribute or a comment.
        return unknown;
      }
      continue;
    case '!':
      advance(s, lexer);
      if (lexer->lookahead == '[') {
        // The grammar has one token for `![`, so a `^` after it begins no reference.
        advance(s, lexer);
        open[count++] = ']';
      }
      continue;
    case '[':
      advance(s, lexer);
      if (lexer->lookahead == '^') {
        // It may begin a reference to a footnote, whose label has no markup. The
        // grammar has one token for `[^]`.
        advance(s, lexer);
        uint32_t label = keep_line(&s->ahead);
        if (lexer->lookahead == ']' || scan_reference_label(s, lexer)) {
          s->ahead.keeps_line = false;
          advance(s, lexer);
          continue;
        }
        go_back(&s->ahead, label);
      }
      open[count++] = ']';
      continue;
    case ']':
      advance(s, lexer);
      closer = c;
      opening = find_opening(open, count, ']');
      {
        size_t label = find_opening(open, count, LABEL_END);
        if (label > opening) {
          closer = LABEL_END;
          opening = label;
        }
      }
      break;
    case ')':
      advance(s, lexer);
      closer = c;
      opening = find_opening(open, count, c);
      break;
    case '=':
    case '+':
    case '-':
    case '*':
    case '_':
    case '^':
    case '~':
      if (after_colon && c == '_' && !is_bracket) {
        return unknown;
      }
      advance(s, lexer);
      if (c == '-' && lexer->lookahead == '-' && !is_bracket &&
          find_opening(open, count, c | BRACED) > 0) {
        // The grammar reads `--` as a dash, also before the `}` of a `-}`.
        return unknown;
      }
      if (lexer->lookahead == '}') {
        opening = find_opening(open, count, c | BRACED);
        if (opening == count && opening_before) {
          opening = 0;
        }
        break;
      }
      if (c == '=' || c == '+' || c == '-') {
        break;
      }
      if (!space_before) {
        opening = find_opening(open, count, c);
        if (opening == count && opening_before) {
          opening = 0;
        }
      }
      if (opening == 0 && !is_whitespace_or_end_next(lexer)) {
        open[count++] = c;
        after_opening = true;
      }
      break;
    default:
      advance(s, lexer);
      continue;
    }

    if (opening == 0) {
      continue;
    }
    if (opening <= outer) {
      return text;
    }
    // Everything inside the element that ends here is closed.
    count = opening - 1;
    if (closer == ']' && count == outer) {
      text = OPENS_BRACKETS;
    }
    if (closer == ']' && (lexer->lookahead == '(' || lexer->lookahead == '[')) {
      // The link goes on with its destination or its label.
      open[count++] = lexer->lookahead == '(' ? ')' : LABEL_END;
      advance(s, lexer);
      // The grammar has one token for `[^`, so this `^` ends no superscript.
      if (open[count - 1] == LABEL_END && lexer->lookahead == '^') {
        advance(s, lexer);
      }
      continue;
    }
    if (count > outer) {
      continue;
    }
    if (closer != ']') {
      return blank_before ? OPENS_NOTHING : OPENS_ELEMENT;
    }
    if (!is_image && scan_span_attribute(s, lexer)) {
      return OPENS_ELEMENT;
    }
    return text;
  }
  return text;
}

// What does the marker begin that the scanner has just passed? Asks `scan_opening`
// only if something in the rest of the paragraph may end the element.
//
// Without that, a paragraph with many markers that nothing closes, such as `~100`,
// would take a scan to its end for each of them.
static Opening check_opening(Scanner *s, TSLexer *lexer, InlineType type,
                             bool is_image) {
  const uint8_t closer = closer_bit(inline_marker(type));
  if (s->closers_gone & closer) {
    return OPENS_NOTHING;
  }
  const uint32_t begin = s->advanced;
  const Opening opening = scan_opening(s, lexer, type, is_image);
  if (opening == OPENS_ELEMENT || s->advanced - begin < LONG_SCAN) {
    return opening;
  }
  // Look on for a marker that may end the element, unless an earlier scan has found
  // one.
  LookAhead *ahead = &s->ahead;
  lexer = &ahead->lexer;
  while (!((ahead->passed.closers | s->closers_ahead) & closer) &&
         !lexer->eof(lexer)) {
    if (lexer->lookahead == '\n') {
      scan_next_line(s, lexer);
    } else {
      advance(s, lexer);
    }
  }
  if (lexer->eof(lexer)) {
    s->closers_gone = ~ahead->passed.closers;
    s->closers_ahead = ahead->passed.closers;
  } else {
    s->closers_ahead |= closer;
  }
  return s->closers_gone & closer ? OPENS_NOTHING : opening;
}

// Zero-width gate at the `[` of a bracketed text or an image, which decides what
// the bracket begins and leaves the parser one way to go on. In
// `[x](a_b_c_d_e)` that is the link, and the `_`s don't begin an emphasis that
// would take precedence. In `[a]b](i)`, the `[` is text, and so is the `(` after a
// later `]`.
static bool parse_bracket_open_check(Scanner *s, TSLexer *lexer,
                                     const bool *valid_symbols,
                                     TokenType check) {
  if (!valid_symbols[check]) {
    return false;
  }
  switch (check_opening(s, lexer, SQUARE_BRACKET_SPAN,
                        check == IMAGE_OPEN_CHECK)) {
  case OPENS_ELEMENT:
    lexer->result_symbol = check;
    return true;
  case OPENS_BRACKETS:
    // Its `]` ends no link around it, and no element goes on after it.
    if (!inline_stack_full(s)) {
      push_inline(s, BRACKET_PAIR, 0);
    }
    break;
  default:
    break;
  }
  lexer->result_symbol = IN_FALLBACK;
  return valid_symbols[IN_FALLBACK];
}

// Parse what follows a `[^`: the label of a reference to a footnote, or a zero-width
// gate like that of `parse_bracket_open_check`, which says if the bracket begins the
// text of a link or is text.
static bool parse_reference_label(Scanner *s, TSLexer *lexer,
                                  const bool *valid_symbols) {
  TSLexer *ahead = look_ahead(s, lexer);
  if (valid_symbols[REFERENCE_LABEL]) {
    uint32_t label = keep_line(&s->ahead);
    if (scan_reference_label(s, ahead)) {
      lexer->mark_end(lexer);
      lexer->result_symbol = REFERENCE_LABEL;
      return true;
    }
    go_back(&s->ahead, label);
  }
  const Opening opening = check_opening(s, ahead, SQUARE_BRACKET_SPAN, false);
  if (opening == OPENS_ELEMENT && valid_symbols[BRACKETED_TEXT_OPEN_CHECK]) {
    lexer->result_symbol = BRACKETED_TEXT_OPEN_CHECK;
    return true;
  }
  if (opening != OPENS_NOTHING && !inline_stack_full(s)) {
    push_inline(s, BRACKET_PAIR, 0);
  }
  lexer->result_symbol = TEXT_BRACKET_CHECK;
  // After an edit, the parser may reuse the `[^` of a reference, and only a label is
  // valid then.
  return valid_symbols[TEXT_BRACKET_CHECK];
}

// Zero-width gate at the `{` of an attribute that follows another one, as in
// `a{.b}{.c}`, or that makes a span of the empty brackets before it, as in
// `[]{.a}`.
static bool parse_attribute_open_check(Scanner *s, TSLexer *lexer) {
  // Not after spaces or marks that a scan above has skipped.
  if (s->advanced > 0 || (s->state & STATE_CONSUMED_INDENT_AT_SCAN_START) ||
      !scan_span_attribute(s, look_ahead(s, lexer))) {
    return false;
  }
  lexer->result_symbol = ATTRIBUTE_OPEN_CHECK;
  return true;
}

// Zero-width token before a `{` that begins the text of a line. An attribute or a
// comment may follow it, as either may follow a space.
static bool parse_line_start_check(Scanner *s, TSLexer *lexer) {
  // Not after the line's indentation, which is such a space.
  if (s->advanced > 0 || (s->state & STATE_CONSUMED_INDENT_AT_SCAN_START)) {
    return false;
  }
  advance(s, lexer);
  // The `{` may also be part of another token, such as `{_` or `{"`.
  if (is_span_marker(lexer->lookahead) || lexer->lookahead == '"' ||
      lexer->lookahead == '\'') {
    return false;
  }
  lexer->result_symbol = LINE_START_CHECK;
  return true;
}

// Consume a `]` in text that belongs to a `[` in text: that of the open
// `BRACKET_PAIR`, or one that the open `SQUARE_BRACKET_SPAN` has counted.
// Exists separately from `parse_span_end` because state mutations on
// `return false` get rolled back. Example: in `![[a]](u)` this takes the first
// `]`, so the second can emit as SPAN_END.
static bool parse_square_bracket_span_text_close(Scanner *s, TSLexer *lexer) {
  if (lexer->lookahead != ']') {
    return false;
  }
  Inline *top = peek_inline(s);
  if (top && top->type == BRACKET_PAIR) {
    remove_inline(s);
  } else {
    Inline *target = find_inline(s, SQUARE_BRACKET_SPAN);
    if (!target || target->data == 0) {
      return false;
    }
    --target->data;
  }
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

// Is the closing marker of an element ahead in its paragraph?
static bool scan_for_span_close(Scanner *s, TSLexer *lexer, char marker) {
  lexer = look_ahead(s, lexer);
  while (!lexer->eof(lexer)) {
    if (lexer->lookahead == marker) {
      return true;
    }
    if (lexer->lookahead == '\n') {
      if (!scan_next_line(s, lexer)) {
        return false;
      }
      continue;
    }
    if (lexer->lookahead == '\\') {
      advance(s, lexer);
      if (lexer->lookahead == '\n') {
        continue;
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
  // A single `*`/`_` is always followed by a whitespace check, and the
  // bracketed variant isn't.
  bool is_single = (s->state & STATE_AFTER_NON_WHITESPACE_CHECK) != 0;
  InlineType to_push = is_single ? inline_type : bracketed_type(inline_type);
  bool has_check = inline_span_type(inline_type) != SpanSingle;
  if (has_check && valid_symbols[SPAN_OPEN_CHECK] &&
      valid_symbols[IN_FALLBACK]) {
    switch (check_opening(s, lexer, to_push, false)) {
    case OPENS_ELEMENT:
      // The mark comes next, and asks for the state of the check above.
      lexer->result_symbol = SPAN_OPEN_CHECK;
      return true;
    case OPENS_UNKNOWN:
      break;
    default:
      token = IN_FALLBACK;
      break;
    }
  }
  // A `{` in text begins an attribute only if a whole one follows, and then it always
  // does. But the scan at the `[` of a link or a span has read an attribute as text. So
  // in brackets, the parser follows both readings.
  if (inline_type == CURLY_BRACKET_SPAN && valid_symbols[IN_FALLBACK]) {
    AttributeScan attribute;
    if (!scan_attribute(s, look_ahead(s, lexer), NULL, &attribute)) {
      token = IN_FALLBACK;
    } else if (valid_symbols[SPAN_OPEN_CHECK] &&
               !find_inline(s, SQUARE_BRACKET_SPAN) &&
               !find_inline(s, PARENS_SPAN)) {
      lexer->result_symbol = SPAN_OPEN_CHECK;
      return true;
    }
  }
  s->state &= ~STATE_AFTER_NON_WHITESPACE_CHECK;
  // If IN_FALLBACK is valid then it means we're processing the
  // `_symbol_fallback` branch (see `grammar.js`).
  if (valid_symbols[IN_FALLBACK]) {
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
    if (open != NULL && open->data < SPAN_IS_DECIDED - 1) {
      ++open->data;
    }
    // Unless the scan above has decided for the fallback, we need to output the
    // token common to both the fallback symbol and the span so the resolver will
    // detect the collision.
    lexer->result_symbol = token;
    return true;
  } else {
    // Only the check above leaves the mark alone, and only for a span that ends.
    bool is_decided = has_check && !valid_symbols[SPAN_OPEN_CHECK];
    // Where the check can't tell, the parser follows two readings. The one with
    // an element ends here if nothing can close it.
    if (!is_decided && is_single_emphasis_or_strong(inline_type) &&
        find_list(s) &&
        !scan_for_span_close(s, lexer, inline_marker(inline_type))) {
      return false;
    }
    lexer->result_symbol = token;
    push_inline(s, to_push, is_decided ? SPAN_IS_DECIDED : 0);
    return true;
  }
}

// Parse a span ending token, either `_` or `_}`.
static bool parse_span_end(Scanner *s, TSLexer *lexer,
                           const bool *valid_symbols, InlineType element,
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
  if (!has_open_element(s)) {
    return false;
  }
  Inline *top = peek_inline(s);
  if (inline_type_family(top->type) != element) {
    return false;
  }
  // If we've chosen any fallback symbols inside the span then we
  // should not accept the span.
  if (top->data > 0 && top->data != SPAN_IS_DECIDED) {
    return false;
  }
  // Right after the marker of a block quote, whose space ends no element, as the space
  // of a ` _` doesn't.
  if (valid_symbols[BLOCK_QUOTE_CONTINUATION] &&
      inline_span_type(top->type) == SpanSingleNoWhitespace) {
    return false;
  }

  if (!scan_span_end_marker(s, lexer, top->type)) {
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
        inline_span_type(element) == SpanSingleNoWhitespace &&
        check_inline_whitespace(lexer);
    if (lexer->lookahead != inline_marker(element) && !ws_close) {
      return false;
    }
  }
  if (valid_symbols[end_token] &&
      parse_span_end(s, lexer, valid_symbols, element, end_token)) {
    return true;
  }
  if (valid_symbols[begin_token] &&
      mark_span_begin(s, lexer, valid_symbols, element, begin_token)) {
    return true;
  }
  return false;
}

// May the next token be the first of its line?
// If not, the scanner needn't ask for the column, see `LineStart`.
static bool may_be_at_line_start(Scanner *s, TSLexer *lexer) {
  switch (s->line_start) {
  case LINE_BEGINS_WITH_TEXT:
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
    // The parser may skip the end of the paragraph, and go on in the next one.
    forget_closers(s);
    lexer->result_symbol = ERROR;
    return true;
  }

  // Right after a `[^`, nothing else may come.
  if (valid_symbols[REFERENCE_LABEL] || valid_symbols[TEXT_BRACKET_CHECK]) {
    return parse_reference_label(s, lexer, valid_symbols);
  }

  if (is_newline && valid_symbols[COMMENT_NEWLINE] &&
      parse_comment_newline(s, lexer)) {
    return true;
  }

  // At the end of the file every open block ends.
  if (lexer->eof(lexer)) {
    s->blocks_to_close = s->open_blocks.size;
  }
  if (s->blocks_to_close > 0 &&
      close_innermost_block(s, lexer, valid_symbols)) {
    return true;
  }

  // A line that goes on with a heading. No scan below may take it for the start
  // of another block.
  Block *top = peek_block(s);
  if (valid_symbols[HEADING_CONTINUATION] && top && top->type == HEADING) {
    return parse_heading_continuation(s, lexer, valid_symbols);
  }

  // Please note that the parse ordering here is quite messy and there's
  // a lot of order dependencies implicit in the implementation.
  // One day we should clean it up but for now just be aware that
  // it's not possible to simply reorder these however we want.

  if (is_newline) {
    if (valid_symbols[TABLE_BLANK_LINE] && parse_table_blank_line(s, lexer)) {
      return true;
    }
    if (parse_newline(s, lexer, valid_symbols, is_blankline)) {
      return true;
    }
    // The look at the next line has moved the lexer, so no scan may go on there.
    if (s->advanced > 0) {
      return false;
    }
  }
  // Where a block may begin, a newline takes in the spaces before it, as after the
  // marker of an item. So they begin no paragraph. In a definition, they are no part
  // of its address. Before text, the spaces are a token of their own, and no token of
  // this scanner begins with them.
  bool in_address =
      top && top->type == LINK_REF_DEF && valid_symbols[EOF_OR_NEWLINE];
  if (!at_line_start && (valid_symbols[NEWLINE] || in_address) &&
      check_inline_whitespace(lexer)) {
    return scan_rest_is_blank(s, lexer) &&
           parse_newline(s, lexer, valid_symbols, false);
  }
  // The last table row of a file that doesn't end with a newline, or a row with
  // spaces after its last `|`, or with text that is in no cell. Otherwise the
  // spaces begin a cell, and no token of this scanner begins with them.
  if (valid_symbols[TABLE_ROW_END_NEWLINE] &&
      (lexer->eof(lexer) || check_inline_whitespace(lexer) ||
       (top && top->type == TABLE_ROW && top->data))) {
    return parse_table_end_newline(s, lexer);
  }

  if (valid_symbols[BLOCK_ATTRIBUTE_END] &&
      parse_block_attribute_end(s, lexer)) {
    return true;
  }

  // The next row or the caption goes on with the table, and doesn't end the block.
  bool table_goes_on = valid_symbols[TABLE_CONTINUES] && s->table_goes_on;
  if (lexer->lookahead != '>' && !table_goes_on &&
      parse_block_quote_lazy_continuation(s, lexer, valid_symbols)) {
    return true;
  }

  // A verbatim may be the first thing in a span, as in "*`a`*". The marker of the
  // span needs this check before the verbatim begins.
  if (valid_symbols[NON_WHITESPACE_CHECK] && lexer->lookahead == '`' &&
      check_non_whitespace(s, lexer)) {
    return true;
  }
  // Needs to be done before indented content spacer and list item continuation
  uint32_t begin = s->advanced;
  if (is_code_block(top)
          ? parse_code_block_end(s, lexer, valid_symbols)
          : parse_code_block_begin_or_verbatim(s, lexer, valid_symbols)) {
    return true;
  }
  // No scan may go on after the characters that this one has passed.
  if (s->advanced > begin) {
    return false;
  }
  // Only at the first mark that this scan reads, and not after spaces or marks
  // that a scan above has skipped.
  if (lexer->lookahead == ':' && s->advanced == 0) {
    if (parse_colon(s, lexer, valid_symbols)) {
      return true;
    }
    // The colons are text, and so is what follows them, as in `::- a` and
    // `:::a> b`. No scan below may take it for the start of another block.
    if (s->advanced > 0) {
      return false;
    }
  }

  if (valid_symbols[INDENTED_CONTENT_SPACER] && !table_goes_on &&
      parse_indented_content_spacer(s, lexer, is_newline)) {
    return true;
  }

  // The markers of the open block quotes come first.
  if (!table_goes_on &&
      !(lexer->lookahead == '>' &&
        s->block_quote_level < open_block_quotes(s)) &&
      parse_item_continuation(lexer, valid_symbols)) {
    if (!is_newline) {
      // Takes in the indentation.
      lexer->mark_end(lexer);
    }
    return true;
  }

  // Verbatim content parsing is responsible for setting VERBATIM_END
  // for normal instances as well.
  if (valid_symbols[VERBATIM_CONTENT] &&
      parse_verbatim_content(s, lexer, valid_symbols)) {
    return true;
  }

  // The newline at the end of the paragraph's text has decided that it ends.
  if (valid_symbols[CLOSE_PARAGRAPH] && !has_open_element(s)) {
    lexer->result_symbol = CLOSE_PARAGRAPH;
    return true;
  }

  bool at_bracket = lexer->lookahead == '>';
  if (parse_block_quote(s, lexer, valid_symbols)) {
    return true;
  }
  // The scan for a block quote marker skips a `>` that is none, as in `>- a`.
  // The line is text, so no other block begins after the `>`.
  if (at_bracket && s->advanced == 1 &&
      lexer->lookahead != ' ' && lexer->lookahead != '\n') {
    return false;
  }
  begin = s->advanced;
  if (parse_heading(s, lexer, valid_symbols)) {
    return true;
  }
  // The same goes for number signs, as in `#- a`.
  if (s->advanced > begin) {
    return false;
  }

  if (parse_bracket_open_check(s, lexer, valid_symbols, IMAGE_OPEN_CHECK) ||
      parse_bracket_open_check(s, lexer, valid_symbols,
                               BRACKETED_TEXT_OPEN_CHECK)) {
    return true;
  }

  switch (lexer->lookahead) {
  case '[':
    begin = s->advanced;
    if (parse_open_bracket(s, lexer, valid_symbols)) {
      return true;
    }
    // The bracket begins no definition, and what this scan has passed is text. So the
    // `\` in `[a]\` may not take it in, nor the `^` in `[a]^ b` below a table. The
    // same goes for a brace, as in `{.a\`.
    if (s->advanced > begin) {
      return false;
    }
    break;
  case ']':
    if (valid_symbols[SQUARE_BRACKET_SPAN_TEXT_CLOSE] &&
        parse_square_bracket_span_text_close(s, lexer)) {
      return true;
    }
    break;
  case '-':
  case '*':
  case '+':
    begin = s->advanced;
    if (lexer->lookahead == '-'   ? parse_dash(s, lexer, valid_symbols)
        : lexer->lookahead == '*' ? parse_star(s, lexer, valid_symbols)
                                  : parse_plus(s, lexer, valid_symbols)) {
      return true;
    }
    // The mark is text, as in `*a`, and so is what this scan has passed after it.
    if (s->advanced > begin) {
      return false;
    }
    break;
  case '|':
    if (parse_table_begin(s, lexer, valid_symbols)) {
      return true;
    }
    break;
  case '{':
    if (valid_symbols[ATTRIBUTE_OPEN_CHECK]) {
      return parse_attribute_open_check(s, lexer);
    }
    if (valid_symbols[LINE_START_CHECK]) {
      return parse_line_start_check(s, lexer);
    }
    begin = s->advanced;
    if (parse_open_curly_bracket(s, lexer, valid_symbols)) {
      return true;
    }
    if (s->advanced > begin) {
      return false;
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
  if (s->advanced == 0 && any_ordered_list_marker(valid_symbols)) {
    ordered_list_marker = scan_ordered_list_marker_token(s, lexer);
    if (ordered_list_marker != IGNORED &&
        handle_ordered_list_marker(s, lexer, valid_symbols,
                                   ordered_list_marker)) {
      return true;
    }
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
  s->blank_line = false;
  s->table_goes_on = false;
  forget_closers(s);
  s->advanced = 0;
}

void *tree_sitter_djot_external_scanner_create() {
  Scanner *s = (Scanner *)ts_malloc(sizeof(Scanner));
  array_init(&s->open_blocks);
  array_init(&s->open_inline);
  s->ahead = (LookAhead){
      .lexer = {.advance = advance_ahead, .eof = is_eof_ahead},
  };
  array_init(&s->ahead.line);
  reset(s);
  return s;
}

void tree_sitter_djot_external_scanner_destroy(void *payload) {
  Scanner *s = (Scanner *)payload;
  array_delete(&s->open_blocks);
  array_delete(&s->open_inline);
  array_delete(&s->ahead.line);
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
  buffer[size++] = (char)s->blank_line;
  buffer[size++] = (char)s->table_goes_on;
  buffer[size++] = (char)s->closers_gone;
  buffer[size++] = (char)s->closers_ahead;

  buffer[size++] = (char)s->open_blocks.size;
  for (size_t i = 0; i < s->open_blocks.size; ++i) {
    Block *b = array_get(&s->open_blocks, i);
    buffer[size++] = (char)b->type;
    buffer[size++] = (char)b->data;
    buffer[size++] = (char)b->strip;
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
    s->blank_line = (bool)buffer[size++];
    s->table_goes_on = (bool)buffer[size++];
    s->closers_gone = (uint8_t)buffer[size++];
    s->closers_ahead = (uint8_t)buffer[size++];

    uint8_t open_blocks = (uint8_t)buffer[size++];
    while (open_blocks-- > 0) {
      BlockType type = (BlockType)buffer[size++];
      uint8_t level = (uint8_t)buffer[size++];
      push_block(s, type, level);
      peek_block(s)->strip = (uint8_t)buffer[size++];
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
  case TABLE_BLANK_LINE:
    return "TABLE_BLANK_LINE";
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
  case BLOCK_QUOTE_LAZY_CONTINUATION:
    return "BLOCK_QUOTE_LAZY_CONTINUATION";

  case VERBATIM_BEGIN:
    return "VERBATIM_BEGIN";
  case VERBATIM_END:
    return "VERBATIM_END";
  case RAW_INLINE_END:
    return "RAW_INLINE_END";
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
  case SPAN_OPEN_CHECK:
    return "SPAN_OPEN_CHECK";
  case ATTRIBUTE_OPEN_CHECK:
    return "ATTRIBUTE_OPEN_CHECK";
  case LINE_START_CHECK:
    return "LINE_START_CHECK";
  case SQUARE_BRACKET_SPAN_TEXT_CLOSE:
    return "SQUARE_BRACKET_SPAN_TEXT_CLOSE";
  case AUTOLINK_BEGIN:
    return "AUTOLINK_BEGIN";
  case REFERENCE_LABEL:
    return "REFERENCE_LABEL";
  case TEXT_BRACKET_CHECK:
    return "TEXT_BRACKET_CHECK";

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
  case CODE_BLOCK_BACKTICKS:
    return "CODE_BLOCK_BACKTICKS";
  case CODE_BLOCK_TILDES:
    return "CODE_BLOCK_TILDES";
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
  case LIST_ITEM:
    return "LIST_ITEM";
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
