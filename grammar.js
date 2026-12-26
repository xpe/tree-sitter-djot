const ELEMENT_PRECEDENCE = 100;

// A marker that begins or ends nothing is a character of the text. Its node has the
// kind "text", so that an editor can tell it from a mark, whose kind is the marker
// itself.
const text = (marker) => alias(marker, "text");

// A line of a heading, which may be empty after the heading's marker.
const heading_line = ($) =>
  choice(
    $._inline_line,
    $._eof_or_newline,
    seq($._line_attribute, choice($._inline_line, $._eof_or_newline)),
  );

export default grammar({
  name: "djot",

  extras: (_) => ["\r"],

  conflicts: ($) => [
    [$.emphasis_begin, $._symbol_fallback],
    [$.strong_begin, $._symbol_fallback],
    [$.superscript_begin, $._symbol_fallback],
    [$.subscript_begin, $._symbol_fallback],
    [$.highlighted_begin, $._symbol_fallback],
    [$.insert_begin, $._symbol_fallback],
    [$.delete_begin, $._symbol_fallback],
    [$.inline_math, $.raw_inline, $._symbol_fallback],
    [$.link_text, $._symbol_fallback],
    [$._curly_bracket_span_begin, $._curly_bracket_span_fallback],
  ],

  rules: {
    document: ($) => repeat($._block_with_section),

    // A section is only valid on the top level, or nested inside other sections.
    // Otherwise standalone headings are used (inside divs for example).
    _block_with_section: ($) => choice($.section, $._block_element, $._newline),
    _block_with_heading: ($) =>
      seq(
        optional($._block_quote_prefix),
        choice($.heading, $._block_element, $._newline),
      ),
    _block_element: ($) => choice($._marked_block, $._paragraph),
    // The blocks that a marker begins, where any other text begins a paragraph.
    _marked_block: ($) =>
      choice(
        $.list,
        $.table,
        $.footnote,
        $.div,
        $.raw_block,
        $.code_block,
        $.thematic_break,
        $.block_quote,
        $.link_reference_definition,
        $.block_attribute,
      ),

    // Section should end by a new header with the same or fewer amount of '#'.
    section: ($) =>
      seq(
        field("heading", $.heading),
        field(
          "content",
          alias(repeat($._block_with_section), $.section_content),
        ),
        $._block_close,
      ),

    // The external scanner allows for an arbitrary number of `#`
    // that can be continued on the next line.
    heading: ($) =>
      seq(
        field("marker", alias($._heading_begin, $.marker)),
        field("content", alias($._heading_content, $.content)),
        $._block_close,
        optional($._eof_or_newline),
      ),
    _heading_content: ($) =>
      seq(
        heading_line($),
        repeat(
          seq(
            optional($._block_quote_prefix),
            alias($._heading_continuation, $.marker),
            heading_line($),
          ),
        ),
      ),

    list: ($) => prec.left(choice($._list, $._list_definition)),

    _list: ($) =>
      seq(
        alias($._list_item, $.list_item),
        repeat(
          seq(
            optional($._block_quote_prefix),
            alias($._list_item, $.list_item),
          ),
        ),
        $._block_close,
      ),

    _list_item: ($) =>
      seq(
        field(
          "marker",
          choice(
            $.list_marker_dash,
            $.list_marker_plus,
            $.list_marker_star,
            $.list_marker_task,
            $.list_marker_decimal_period,
            $.list_marker_decimal_paren,
            $.list_marker_decimal_parens,
            $.list_marker_lower_alpha_period,
            $.list_marker_lower_alpha_paren,
            $.list_marker_lower_alpha_parens,
            $.list_marker_upper_alpha_period,
            $.list_marker_upper_alpha_paren,
            $.list_marker_upper_alpha_parens,
            $.list_marker_lower_roman_period,
            $.list_marker_lower_roman_paren,
            $.list_marker_lower_roman_parens,
            $.list_marker_upper_roman_period,
            $.list_marker_upper_roman_paren,
            $.list_marker_upper_roman_parens,
          ),
        ),
        field("content", $.list_item_content),
      ),

    list_marker_task: ($) =>
      prec.right(
        seq(
          $._list_marker_task_begin,
          field("checkmark", choice($.checked, $.unchecked)),
          // The box may also end its line.
          optional($._whitespace1),
        ),
      ),
    checked: (_) => seq("[", choice("x", "X"), "]"),
    unchecked: (_) => seq("[", " ", "]"),

    _list_definition: ($) =>
      seq(
        alias($._list_item_definition, $.list_item),
        repeat(
          seq(
            optional($._block_quote_prefix),
            alias($._list_item_definition, $.list_item),
          ),
        ),
        $._block_close,
      ),
    _list_item_definition: ($) =>
      seq(
        field("marker", $.list_marker_definition),
        choice(
          seq(
            choice(
              seq(
                field("term", alias($._paragraph_content, $.term)),
                choice($._eof_or_newline, $._close_paragraph),
              ),
              // A marker that ends its line has no term. The definition begins on
              // a line below it, and a blank line may come first, as after a term.
              seq(
                choice($._newline, $._eof_or_newline),
                optional($._eof_or_newline),
              ),
            ),
            field(
              "definition",
              alias(repeat($._definition_block), $.definition),
            ),
          ),
          // Only a paragraph is a term. Another block begins the definition.
          field("definition", alias($._definition_without_term, $.definition)),
        ),
        $._list_item_end,
      ),
    _definition_without_term: ($) =>
      seq(choice($.heading, $._marked_block), repeat($._definition_block)),
    _definition_block: ($) =>
      seq(
        optional($._block_quote_prefix),
        $._list_item_continuation,
        $._block_with_heading,
      ),

    list_item_content: ($) =>
      seq(
        // The marker may end the file.
        choice($._block_with_heading, $._eof_or_newline),
        $._indented_content_spacer,
        optional(
          repeat(
            seq(
              optional($._block_quote_prefix),
              $._list_item_continuation,
              $._block_with_heading,
              $._indented_content_spacer,
            ),
          ),
        ),
        $._list_item_end,
      ),

    table: ($) =>
      prec.right(
        seq(
          $._table_row,
          repeat(
            seq(
              repeat(alias($._table_continues, $.block_quote_marker)),
              $._table_row,
            ),
          ),
          optional(
            seq(
              // Blank lines may come before the caption.
              repeat($._table_blank_line),
              repeat(alias($._table_continues, $.block_quote_marker)),
              $.table_caption,
            ),
          ),
        ),
      ),
    _table_row: ($) => choice($.table_header, $.table_separator, $.table_row),
    table_header: ($) =>
      seq(
        alias($._table_header_begin, "|"),
        repeat($._table_cell),
        $._table_row_end_newline,
      ),
    table_separator: ($) =>
      seq(
        alias($._table_separator_begin, "|"),
        repeat($._table_cell_alignment),
        $._table_row_end_newline,
      ),
    table_row: ($) =>
      seq(
        alias($._table_row_begin, "|"),
        repeat($._table_cell),
        $._table_row_end_newline,
      ),
    _table_cell: ($) =>
      seq(
        // An empty cell, as in `||`, has no node.
        optional(alias($._inline, $.table_cell)),
        alias($._table_cell_end, "|"),
      ),
    _table_cell_alignment: ($) =>
      seq(
        // Note that alignment appearance is already checked in the external
        // scanner when `_table_separator_begin` is output.
        // Therefore this regex can be simplified.
        alias(token.immediate(/[^|]+/), $.table_cell_alignment),
        alias($._table_cell_end, "|"),
      ),
    table_caption: ($) =>
      seq(
        field("marker", alias($._table_caption_begin, $.marker)),
        field("content", alias($._paragraph_content, $.content)),
        $._table_caption_end,
      ),

    footnote: ($) =>
      seq(
        $._footnote_mark_begin,
        $.footnote_marker_begin,
        field("label", alias($._definition_label, $.reference_label)),
        alias("]:", $.footnote_marker_end),
        $._whitespace,
        // Without content, the file ends right after the marker.
        choice(field("content", $.footnote_content), $._footnote_end),
      ),
    footnote_content: ($) =>
      seq(
        $._block_with_heading,
        $._indented_content_spacer,
        optional(
          repeat(
            seq(
              optional($._block_quote_prefix),
              $._footnote_continuation,
              $._block_with_heading,
              $._indented_content_spacer,
            ),
          ),
        ),
        $._footnote_end,
      ),

    div: ($) =>
      seq(
        $._div_marker_begin,
        $._eof_or_newline,
        field("content", alias(repeat($._block_with_heading), $.content)),
        optional($._block_quote_prefix),
        $._block_close,
        optional(seq(alias($._div_end, $.div_marker_end), $._eof_or_newline)),
      ),
    _div_marker_begin: ($) =>
      seq(
        $._div_opener_check,
        alias($._div_begin, $.div_marker_begin),
        optional($._whitespace1),
        optional(seq(field("class", $.class_name), optional($._whitespace1))),
      ),
    class_name: (_) => /[\w:-]+/,

    code_block: ($) =>
      seq(
        alias($._code_block_begin, $.code_block_marker_begin),
        $._whitespace,
        optional(
          seq(
            field("language", alias($._code_language, $.language)),
            optional($._whitespace1),
          ),
        ),
        $._eof_or_newline,
        choice(field("code", $.code), optional($._block_quote_prefix)),
        $._block_close,
        optional(
          seq(
            alias($._code_block_end, $.code_block_marker_end),
            $._eof_or_newline,
          ),
        ),
      ),
    raw_block: ($) =>
      seq(
        alias($._code_block_begin, $.raw_block_marker_begin),
        $._whitespace,
        field("info", $.raw_block_info),
        optional($._whitespace1),
        $._eof_or_newline,
        choice(
          field("content", alias($.code, $.content)),
          optional($._block_quote_prefix),
        ),
        $._block_close,
        optional(
          seq(
            alias($._code_block_end, $.raw_block_marker_end),
            $._eof_or_newline,
          ),
        ),
      ),
    raw_block_info: ($) =>
      seq(
        field("marker", alias("=", $.language_marker)),
        optional(field("language", alias($._raw_block_format, $.language))),
      ),

    // The format of a raw inline.
    language: (_) => /[^\n\r\t {}]+/,
    // After a fence, the language is the rest of the word. The scanner begins a code
    // block only if one word without a backtick, or nothing, follows the fence.
    _code_language: (_) => /[^=`\n\r\t ][^`\n\r\t ]*/,
    _raw_block_format: (_) => /[^`\n\r\t ]+/,
    // Only the last line may end at the end of the file. A repeated line that
    // could would repeat there forever, as an empty line that consumes nothing.
    code: ($) =>
      prec.left(
        choice(
          seq(
            repeat1(seq(optional($._block_quote_prefix), $._line)),
            // The markers may also be those before the closing fence.
            optional(
              choice(
                $._block_quote_prefix,
                seq(optional($._block_quote_prefix), $._last_line),
              ),
            ),
          ),
          seq(optional($._block_quote_prefix), $._last_line),
        ),
      ),
    _line: ($) => seq(/[^\n]*/, $._newline),
    _last_line: ($) => seq(/[^\n]*/, $._eof_or_newline),

    thematic_break: ($) =>
      seq(
        choice($._thematic_break_dash, $._thematic_break_star),
        $._eof_or_newline,
      ),

    block_quote: ($) =>
      seq(
        alias($._block_quote_begin, $.block_quote_marker),
        // The first line may be empty, and so may the whole block quote.
        optional(field("content", alias($._block_quote_content, $.content))),
        $._block_close,
      ),
    _block_quote_content: ($) =>
      seq(
        choice($.heading, $._block_element, $._block_quote_line),
        repeat($._block_quote_line),
      ),
    _block_quote_line: ($) =>
      choice(
        seq(
          $._block_quote_prefix,
          optional(choice($.heading, $._block_element)),
        ),
        // A lazy line has no marker.
        seq($._block_quote_lazy_continuation, $._block_element),
      ),
    _block_quote_prefix: ($) =>
      prec.left(
        repeat1(
          prec.left(alias($._block_quote_continuation, $.block_quote_marker)),
        ),
      ),

    link_reference_definition: ($) =>
      seq(
        $._link_ref_def_mark_begin,
        "[",
        optional(field("label", alias($._definition_label, $.link_label))),
        "]",
        ":",
        optional($._whitespace1),
        optional(
          seq(
            // The first line may be empty.
            optional($._link_destination_newline),
            field("destination", $.link_destination),
          ),
        ),
        // Takes in the spaces before it.
        $._eof_or_newline,
        $._block_close,
      ),
    // The label of a link or a footnote has no markup, and ends at the first `]`.
    _definition_label: (_) => token.immediate(/[^\]\n]+/),
    // Its lines may have spaces too. It goes on over the lines below that begin with
    // a space, also where such a line would begin another block.
    link_destination: ($) =>
      seq(
        $._link_destination_line,
        repeat(seq($._link_destination_newline, $._link_destination_line)),
      ),
    _link_destination_line: (_) => /\S([^\n]*\S)?/,
    _link_destination_newline: ($) =>
      seq(
        $._newline_inline,
        optional($._block_quote_prefix),
        optional($._whitespace1),
      ),

    block_attribute: ($) =>
      seq(
        alias($._block_attribute_begin, "{"),
        field(
          "args",
          alias(
            repeat(
              choice(
                $.class,
                $.identifier,
                $.key_value,
                alias($._comment, $.comment),
                $._whitespace1,
                $._newline,
              ),
            ),
            $.args,
          ),
        ),
        "}",
        $._block_attribute_end,
      ),
    class: ($) => seq(".", alias($.class_name, "class")),
    identifier: (_) => token(seq("#", token.immediate(/[^\s\}]+/))),
    key_value: ($) => seq(field("key", $.key), "=", field("value", $.value)),
    key: ($) => $._attribute_name,
    value: ($) =>
      choice(
        seq(
          '"',
          optional($._value_first_line),
          // A quoted value of an inline attribute may go on over several lines.
          optional(
            seq(
              $._value_newline,
              repeat(seq($._value_line, $._value_newline)),
              optional($._value_line),
            ),
          ),
          '"',
        ),
        $._attribute_name,
      ),
    // A backslash escapes a character on the first line of a value alone.
    _value_first_line: (_) => /([^"\\\r\n]|\\[^\r\n]?)+/,
    _value_line: (_) => /[^"\r\n]+/,
    _value_newline: ($) => choice($._newline_inline, $._quoted_line_begin),
    _attribute_name: (_) => /[\w:-]+/,

    // Paragraphs are a bit special parsing wise as it's the "fallback"
    // block, where everything that doesn't fit will go.
    // There's no "start" token and they're not tracked by the external scanner.
    //
    // Instead they're ended by either a blankline or by an explicit
    // `_close_paragraph` token (by for instance div markers).
    //
    // Lines inside paragraphs are handled by the `_newline_inline` token
    // that's a newline character only valid inside an `_inline` context.
    // When the `newline_inline` token is no longer valid, the `_newline`
    // token can be emitted which closes the paragraph content.
    _paragraph: ($) =>
      seq(
        alias($._paragraph_content, $.paragraph),
        // Blankline is split out from paragraph to enable textobject
        // to not select newline up to following text.
        choice($._eof_or_newline, $._close_paragraph),
      ),
    _paragraph_content: ($) =>
      // Newlines inside inline blocks should be of the `_newline_inline` type.
      seq(
        $._inline,
        repeat(
          seq(
            $._newline_inline,
            optional($._block_quote_prefix),
            choice($._inline, seq($._line_attribute, optional($._inline))),
          ),
        ),
        // Last newline can be of the normal variant to signal the end of the paragraph.
        $._eof_or_newline,
      ),
    // In a block quote, a later line of a paragraph begins with the markers of the
    // quote. They're no part of the text, also where the line is inside an element.
    _quoted_line_begin: ($) => seq($._newline_inline, $._block_quote_prefix),

    _whitespace: (_) => token.immediate(/[ \t]*/),
    _whitespace1: (_) => token.immediate(/[ \t]+/),

    _inline: ($) =>
      prec.left(
        repeat1(choice($._inline_element, $._newline_inline, $._whitespace1)),
      ),

    _inline_without_trailing_space: ($) =>
      seq(
        prec.left(
          repeat(choice($._inline_element, $._newline_inline, $._whitespace1)),
        ),
        $._inline_element,
      ),

    _inline_element: ($) =>
      prec.left(
        choice(
          // Span is declared separately because it always parses an `inline_attribute`,
          // while the attribute is optional for everything else.
          $.span,
          // Parse standalone attributes (`text {.c}`) too.
          $._standalone_inline_attribute,
          // As an element, and not beside `_newline_inline` in `_inline`, because a
          // marker such as `*}` may come right after it.
          seq($._quoted_line_begin, optional($._line_attribute)),
          seq($._newline_inline, $._line_attribute),
          // A `{` right after an element belongs to it, so prefer that to a new
          // element that begins with the `{`.
          prec.right(
            seq(
              choice(
                $._smart_punctuation,
                $.backslash_escape,
                $.hard_line_break,
                // Elements containing other inline elements needs to have the same precedence level
                // so we can choose the element that's closed first.
                //
                // For example:
                //
                //     *[x](y*)
                //
                // Should parse a strong element instead of a link because it's closed before the link.
                //
                // They also need a higher precedence than the fallback tokens so that:
                //
                //     _a_
                //
                // Is parsed as emphasis instead of just text with `_symbol_fallback` tokens.
                prec.dynamic(ELEMENT_PRECEDENCE, $.emphasis),
                prec.dynamic(ELEMENT_PRECEDENCE, $.strong),
                prec.dynamic(ELEMENT_PRECEDENCE, $.highlighted),
                prec.dynamic(ELEMENT_PRECEDENCE, $.superscript),
                prec.dynamic(ELEMENT_PRECEDENCE, $.subscript),
                prec.dynamic(ELEMENT_PRECEDENCE, $.insert),
                prec.dynamic(ELEMENT_PRECEDENCE, $.delete),
                // The scanner has decided on a reference before its label.
                $.footnote_reference,
                prec.dynamic(ELEMENT_PRECEDENCE, $._image),
                prec.dynamic(ELEMENT_PRECEDENCE, $._link),
                $.autolink,
                $.verbatim,
                alias($.inline_math, $.math),
                $.raw_inline,
                $.symbol,
                $._standalone_inline_comment,
                // Text and the symbol fallback matches everything not matched elsewhere.
                $._symbol_fallback,
                $._text,
              ),
              optional(
                // We need a separate fallback token for the opening `{`
                // for the parser to recognize the conflict.
                choice(
                  // Use precedence for inline attribute as well to allow
                  // closure before other elements.
                  seq(
                    prec.dynamic(
                      2 * ELEMENT_PRECEDENCE,
                      field("attribute", $.inline_attribute),
                    ),
                    optional($._more_inline_attributes),
                  ),
                  $._curly_bracket_span_fallback,
                ),
              ),
            ),
          ),
        ),
      ),

    _inline_line: ($) => seq($._inline, $._eof_or_newline),

    _smart_punctuation: ($) =>
      choice($.quotation_marks, $.ellipsis, $.em_dash, $.en_dash),
    // It would be nice to be able to mark bare " and ', but then we'd have to be smarter
    // so we don't mark the ' in `it's`. Not sure if we can do that in a correct way.
    quotation_marks: (_) => token(choice('{"', '"}', "{'", "'}", '\\"', "\\'")),
    ellipsis: (_) => "...",
    em_dash: (_) => "---",
    en_dash: (_) => "--",

    backslash_escape: (_) => /\\[^\r\n]/,

    autolink: ($) => seq(alias($._autolink_begin, "<"), /[^<>\s]+/, ">"),

    symbol: (_) => token(seq(":", /[\w\d_-]+/, ":")),

    // Each `_*_open` rule below groups an element's opening marker with the
    // zero-width tokens that follow it. As a direct child of the element, such a
    // token would hide a bracket right after the marker, as in `_(a)_`: a lookup
    // of the node at an empty range, which Helix makes to match brackets, takes
    // an empty node before the node that starts at the same position. It passes
    // over a group, which ends where the bracket starts.

    // Emphasis and strong are a little special as they don't allow spaces next
    // to begin and end markers unless using the bracketed variant.
    // The strategy to solve this:
    //
    // Begin: Use the zero-width `$._non_whitespace_check` token to avoid the `_ ` case.
    // End: Use `$._inline_without_trailing_space` to match inline without a trailing space
    //      and let the end token in the external scanner consume space for the `_}` case
    //      and not for the `_` case.
    emphasis: ($) =>
      seq(
        $._emphasis_open,
        field("content", alias($._inline_without_trailing_space, $.content)),
        field("end_marker", $.emphasis_end),
      ),
    _emphasis_open: ($) =>
      seq(
        field("begin_marker", $.emphasis_begin),
        optional($._span_open_check),
        $._emphasis_mark_begin,
      ),
    emphasis_begin: ($) => choice("{_", seq("_", $._non_whitespace_check)),

    strong: ($) =>
      seq(
        $._strong_open,
        field("content", alias($._inline_without_trailing_space, $.content)),
        field("end_marker", $.strong_end),
      ),
    _strong_open: ($) =>
      seq(
        field("begin_marker", $.strong_begin),
        optional($._span_open_check),
        $._strong_mark_begin,
      ),
    strong_begin: ($) => choice("{*", seq("*", $._non_whitespace_check)),

    // The syntax description isn't clear about if non-bracket can contain surrounding spaces.
    // The live playground suggests that yes they can, although it's a bit inconsistent.
    superscript: ($) =>
      seq(
        $._superscript_open,
        field("content", alias($._inline_without_trailing_space, $.content)),
        field("end_marker", $.superscript_end),
      ),
    _superscript_open: ($) =>
      seq(
        field("begin_marker", $.superscript_begin),
        optional($._span_open_check),
        $._superscript_mark_begin,
      ),
    superscript_begin: ($) => choice("{^", seq("^", $._non_whitespace_check)),

    subscript: ($) =>
      seq(
        $._subscript_open,
        field("content", alias($._inline_without_trailing_space, $.content)),
        field("end_marker", $.subscript_end),
      ),
    _subscript_open: ($) =>
      seq(
        field("begin_marker", $.subscript_begin),
        optional($._span_open_check),
        $._subscript_mark_begin,
      ),
    subscript_begin: ($) => choice("{~", seq("~", $._non_whitespace_check)),

    highlighted: ($) =>
      seq(
        $._highlighted_open,
        field("content", alias($._inline, $.content)),
        field("end_marker", $.highlighted_end),
      ),
    _highlighted_open: ($) =>
      seq(
        field("begin_marker", $.highlighted_begin),
        optional($._span_open_check),
        $._highlighted_mark_begin,
      ),
    highlighted_begin: (_) => "{=",
    insert: ($) =>
      seq(
        $._insert_open,
        field("content", alias($._inline, $.content)),
        field("end_marker", $.insert_end),
      ),
    _insert_open: ($) =>
      seq(
        field("begin_marker", $.insert_begin),
        optional($._span_open_check),
        $._insert_mark_begin,
      ),
    insert_begin: (_) => "{+",
    delete: ($) =>
      seq(
        $._delete_open,
        field("content", alias($._inline, $.content)),
        field("end_marker", $.delete_end),
      ),
    _delete_open: ($) =>
      seq(
        field("begin_marker", $.delete_begin),
        optional($._span_open_check),
        $._delete_mark_begin,
      ),
    delete_begin: (_) => "{-",

    footnote_reference: ($) =>
      seq(
        $.footnote_marker_begin,
        $.reference_label,
        alias("]", $.footnote_marker_end),
      ),
    footnote_marker_begin: (_) => "[^",

    _image: ($) =>
      choice(
        $.full_reference_image,
        $.collapsed_reference_image,
        $.inline_image,
      ),
    full_reference_image: ($) =>
      seq(field("description", $.image_description), $._link_label),
    collapsed_reference_image: ($) =>
      seq(field("description", $.image_description), token.immediate("[]")),
    inline_image: ($) =>
      seq(
        field("description", $.image_description),
        field("destination", $.inline_link_destination),
      ),

    image_description: ($) =>
      seq(
        $._image_description_open,
        optional($._inline),
        alias($._square_bracket_span_end, "]"),
      ),
    _image_description_open: ($) =>
      seq(
        $._image_description_begin,
        $._image_open_check,
        $._square_bracket_span_mark_begin,
      ),
    _image_description_begin: (_) => "![",

    _link: ($) =>
      choice($.full_reference_link, $.collapsed_reference_link, $.inline_link),
    full_reference_link: ($) => seq(field("text", $.link_text), $._link_label),
    collapsed_reference_link: ($) =>
      seq(field("text", $.link_text), token.immediate("[]")),
    inline_link: ($) =>
      seq(
        field("text", $.link_text),
        field("destination", $.inline_link_destination),
      ),

    link_text: ($) =>
      choice(
        seq(
          $._bracketed_text_open,
          $._inline,
          // Alias to "]" to allow us to highlight it in Neovim.
          // Maybe some bug, or some undocumented behavior?
          alias($._square_bracket_span_end, "]"),
        ),
        // Required as we track fallback characters between bracketed begin and end,
        // but when it's empty it skips blocks the inline link destination.
        // This is an easy workaround for that special case.
        "[]",
      ),

    span: ($) =>
      choice(
        seq(
          $._bracketed_text_open,
          field("content", alias($._inline, $.content)),
          // Prefer span over regular text + inline attribute.
          prec.dynamic(
            ELEMENT_PRECEDENCE,
            alias($._square_bracket_span_end, "]"),
          ),
          field("attribute", $.inline_attribute),
          optional($._more_inline_attributes),
        ),
        // The brackets may be empty, as in `[]{.a}`.
        seq("[]", $._more_inline_attributes),
      ),

    _bracketed_text_open: ($) =>
      seq(
        // The text may begin with a `^`, as in `[^a [b] c](u)`.
        choice($._bracketed_text_begin, alias("[^", "[")),
        $._bracketed_text_open_check,
        $._square_bracket_span_mark_begin,
      ),
    _bracketed_text_begin: (_) => "[",

    // The `{` after the space may also be text, as in `a {b} c`. Prefer to take
    // the space and the `{` together here to a space on its own.
    _standalone_inline_attribute: ($) =>
      prec(
        1,
        seq(
          $._whitespace1,
          choice(
            seq(
              prec.dynamic(
                2 * ELEMENT_PRECEDENCE,
                field("attribute", $.inline_attribute),
              ),
              optional($._more_inline_attributes),
            ),
            $._curly_bracket_span_fallback,
          ),
        ),
      ),

    // At the start of a later line, no space comes before an attribute or a comment.
    // The scanner emits a zero-width token there in place of the space.
    _line_attribute: ($) =>
      seq(
        $._line_start_check,
        choice(
          $._curly_bracket_span_fallback,
          seq(
            choice(
              prec.dynamic(
                2 * ELEMENT_PRECEDENCE,
                field("attribute", $.inline_attribute),
              ),
              $.inline_comment,
            ),
            optional($._more_inline_attributes),
          ),
        ),
      ),

    // Several attributes may follow each other, as in `a{.b}{.c}`.
    _more_inline_attributes: ($) =>
      repeat1(
        seq(
          $._attribute_open_check,
          prec.dynamic(
            2 * ELEMENT_PRECEDENCE,
            field("attribute", $.inline_attribute),
          ),
        ),
      ),

    inline_attribute: ($) =>
      seq(
        $._curly_bracket_span_begin,
        optional($._span_open_check),
        $._curly_bracket_span_mark_begin,
        alias(
          repeat(
            choice(
              $.class,
              $.identifier,
              $.key_value,
              alias($._comment, $.comment),
              $._whitespace1,
              $._newline_inline,
            ),
          ),
          $.args,
        ),
        alias($._curly_bracket_span_end, "}"),
      ),
    _curly_bracket_span_begin: (_) => "{",

    _bracketed_text: ($) =>
      seq(
        $._bracketed_text_begin,
        $._square_bracket_span_mark_begin,
        $._inline,
        $._square_bracket_span_end,
      ),

    _link_label: ($) =>
      seq(
        $._link_label_open,
        field("label", alias($._inline, $.link_label)),
        alias($._square_bracket_span_end, "]"),
      ),
    _link_label_open: ($) => seq("[", $._square_bracket_span_mark_begin),
    inline_link_destination: ($) =>
      seq(
        $._parens_span_open,
        // The url may be empty, as in `[a]()`.
        optional($._inline_link_url),
        alias($._parens_span_end, ")"),
      ),
    _parens_span_open: ($) =>
      seq($._parens_span_begin, $._parens_span_mark_begin),
    _inline_link_url: ($) =>
      // Can escape `)`, but shouldn't capture it.
      repeat1(
        choice(/([^\)\n]|\\\))+/, $._newline_inline, $._quoted_line_begin),
      ),
    _parens_span_begin: (_) => "(",

    _comment: ($) =>
      seq(
        "%",
        field(
          "content",
          alias(
            repeat(
              choice(
                /[^%}\n]/,
                seq($._comment_newline, optional($._block_quote_prefix)),
              ),
            ),
            $.content,
          ),
        ),
        choice(alias($._comment_end_marker, "%"), $._comment_close),
      ),

    // The space before a comment isn't part of it, so its node begins at the `{`.
    _standalone_inline_comment: ($) => seq($._whitespace1, $.inline_comment),
    inline_comment: ($) =>
      seq(
        alias($._inline_comment_begin, "{"),
        $._curly_bracket_span_mark_begin,
        $._comment,
        alias($._curly_bracket_span_end, "}"),
      ),

    // The scanner ends the verbatim with a token of its own where a whole format
    // follows. After math too, the format makes the content raw, and the `$` is a
    // part of the element.
    raw_inline: ($) =>
      seq(
        optional(field("math_marker", alias(choice("$$", "$"), $.math_marker))),
        field(
          "begin_marker",
          alias($._verbatim_begin, $.raw_inline_marker_begin),
        ),
        field("content", alias($._verbatim_text, $.content)),
        field("end_marker", alias($._raw_inline_end, $.raw_inline_marker_end)),
        field("attribute", $.raw_inline_attribute),
      ),
    raw_inline_attribute: ($) =>
      seq(token.immediate("{="), field("language", $.language), "}"),
    // `$` and a verbatim is math in the line, and `$$` is math on display. Both
    // are parts of a paragraph.
    inline_math: ($) =>
      seq(
        field("math_marker", alias(choice("$$", "$"), $.math_marker)),
        field("begin_marker", alias($._verbatim_begin, $.math_marker_begin)),
        field("content", alias($._verbatim_text, $.content)),
        field("end_marker", alias($._verbatim_end, $.math_marker_end)),
      ),
    verbatim: ($) =>
      seq(
        field(
          "begin_marker",
          alias($._verbatim_begin, $.verbatim_marker_begin),
        ),
        field("content", alias($._verbatim_text, $.content)),
        field("end_marker", alias($._verbatim_end, $.verbatim_marker_end)),
      ),
    // The scanner emits a token for each line of the content. In a block quote, it ends
    // one at the newline, and the markers of the quote come before the next one.
    _verbatim_text: ($) =>
      repeat1(
        choice(
          $._verbatim_content,
          alias($._block_quote_continuation, $.block_quote_marker),
        ),
      ),

    // These exists to explicit trigger an LR collision with existing
    // prefixes. A collision isn't detected with a string and the
    // catch-all `_text` regex.
    //
    // Don't use dynamic precedence on the fallback, instead use it
    // on span end tokens to prevent these branches from getting pruned
    // when the tree grows large.
    //
    // Block level collisions handled by the scanner scanning ahead.
    _symbol_fallback: ($) =>
      choice(
        // Standalone span markers are required for backtracking.
        text("_"),
        text("*"),
        text("^"),
        text("~"),
        // Whitespace sensitive
        seq(
          choice(text("{_"), seq(text("_"), $._non_whitespace_check)),
          choice($._emphasis_mark_begin, $._in_fallback),
        ),
        seq(
          choice(text("{*"), seq(text("*"), $._non_whitespace_check)),
          choice($._strong_mark_begin, $._in_fallback),
        ),
        seq(
          choice(text("{^"), seq(text("^"), $._non_whitespace_check)),
          choice($._superscript_mark_begin, $._in_fallback),
        ),
        seq(
          choice(text("{~"), seq(text("~"), $._non_whitespace_check)),
          choice($._subscript_mark_begin, $._in_fallback),
        ),
        // Only bracketed versions
        seq(text("{="), choice($._highlighted_mark_begin, $._in_fallback)),
        seq(text("{+"), choice($._insert_mark_begin, $._in_fallback)),
        seq(text("{-"), choice($._delete_mark_begin, $._in_fallback)),

        // Bracketed spans
        seq(text("[^"), $._text_bracket_check),
        // The label of a reference isn't empty.
        text("[^]"),
        seq(
          text("!["),
          choice($._square_bracket_span_mark_begin, $._in_fallback),
        ),
        seq(
          text("["),
          choice($._square_bracket_span_mark_begin, $._in_fallback),
        ),
        seq(text("("), choice($._parens_span_mark_begin, $._in_fallback)),
        $._curly_bracket_span_fallback,
        text(")"),
        text("]"),
        text("}"),
        text(">"),
        // The `]` of brackets in text, or empty ones, which may be a link's text too. A
        // `[` right after them begins the label of a link or nothing, so a `[^` begins
        // no reference there.
        prec.right(
          seq(
            choice(text($._square_bracket_span_text_close), text("[]")),
            optional(seq(text("[^"), $._text_bracket_check)),
          ),
        ),

        // A `<` that begins no autolink.
        text("<"),

        // Math
        text("$$"),
        text("$"),
      ),

    // A `{` in text. It branches from an inline attribute, which may follow any
    // element or a space.
    _curly_bracket_span_fallback: ($) =>
      seq(text("{"), choice($._curly_bracket_span_mark_begin, $._in_fallback)),

    // It's a bit faster with repeat1 here.
    _text: ($) => repeat1(choice($._word, /\S/)),

    // A run of letters and digits is one token, because that makes parsing
    // faster than a token for each character does.
    // `_` isn't included as it may open or close emphasis inside a word.
    _word: (_) => /[\p{L}\p{M}\p{N}]+/,
  },

  externals: ($) => [
    // Used as default value in scanner, should never be referenced.
    $._ignored,

    // Token to implicitly terminate open blocks,
    // for instance in this case:
    //
    //    ::::
    //    :::
    //    txt
    //    ::::   <- closes both divs
    //
    // `_block_close` is used to close both open divs,
    // and the outer most div consumes the optional ending div marker.
    $._block_close,

    // Different kinds of newlines are handled by the external scanner so
    // we can manually track indent (and reset it on newlines).
    $._eof_or_newline,
    // `_newline` is a regular newline, and is used to end paragraphs and other blocks.
    $._newline,
    // `_newline_inline` is a newline that's only valid inside an inline context, and
    // between the lines of a definition's destination.
    // It contains logic on when to terminate a paragraph.
    // When a paragraph should be closed, `_newline_inline` will not be valid,
    // so `_newline` will have to be used, which is only valid at the end of a paragraph.
    $._newline_inline,
    // A zero-width whitespace check token.
    $._non_whitespace_check,
    // A hard line break that doesn't consume a newline.
    $.hard_line_break,

    // Blocks.
    // The external scanner keeps a stack of blocks for context in order to
    // match and close against open blocks.

    // Headings open and close sections, but they're not exposed to `grammar.js`
    // but is used by the external scanner internally.
    $._heading_begin,
    // Heading continuation can continue a heading, but only if
    // they match the number of `#` (or there's no `#`).
    // A line that begins another block ends the heading.
    $._heading_continuation,

    // Zero-width gate emitted before `_div_begin` when a `:::` fence opens
    // (rather than closes) a div.
    $._div_opener_check,
    // Matches div markers with varying number of `:`.
    $._div_begin,
    $._div_end,
    // Matches code block markers with varying number of ` or ~.
    $._code_block_begin,
    $._code_block_end,
    // There are lots of lists in Djot that shouldn't be mixed.
    // Parsing a list marker opens or closes lists depending on the marker type.
    $.list_marker_dash,
    $.list_marker_star,
    $.list_marker_plus,
    // `list_marker_task_begin` only matches opening `- `, `+ `, or `* `, but
    // only if followed by a valid task box.
    // This is done to allow the task box markers like `x` to have their own token.
    $._list_marker_task_begin,
    $.list_marker_definition,
    $.list_marker_decimal_period,
    $.list_marker_lower_alpha_period,
    $.list_marker_upper_alpha_period,
    $.list_marker_lower_roman_period,
    $.list_marker_upper_roman_period,
    $.list_marker_decimal_paren,
    $.list_marker_lower_alpha_paren,
    $.list_marker_upper_alpha_paren,
    $.list_marker_lower_roman_paren,
    $.list_marker_upper_roman_paren,
    $.list_marker_decimal_parens,
    $.list_marker_lower_alpha_parens,
    $.list_marker_upper_alpha_parens,
    $.list_marker_lower_roman_parens,
    $.list_marker_upper_roman_parens,
    // List item continuation consumes whitespace indentation for lists.
    $._list_item_continuation,
    // `_list_item_end` is responsible for closing an open list,
    // if indent or list markers are mismatched.
    $._list_item_end,
    // `_indented_content_spacer` is either a blankline separating
    // indented content or a zero-width marker if content continues immediately.
    //
    //    - a
    //              <- spacer
    //      ```
    //      x
    //      ```
    //      b       <- zero-width spacer (followed by a list item continuation).
    //
    $._indented_content_spacer,
    // Paragraphs are anonymous blocks and open blocks aren't tracked by the
    // external scanner. `close_paragraph` is a marker that's responsible
    // for closing the paragraph early, for example on a div marker.
    $._close_paragraph,
    $._block_quote_begin,
    // `block_quote_continuation` continues an open block quote, and can be included
    // in other elements. For example:
    //
    //    > a   <- `block_quote_begin` (before the paragraph)
    //    > b   <- `block_quote_continuation` (inside the paragraph)
    //
    $._block_quote_continuation,
    $._thematic_break_dash,
    $._thematic_break_star,
    // Footnotes have significant whitespace and can contain blocks,
    // the same as lists.
    $._footnote_mark_begin,
    $._footnote_continuation,
    $._footnote_end,
    // Begins a link reference definition where the line has a label and a colon.
    // Otherwise the `[` begins text.
    $._link_ref_def_mark_begin,
    // Table begin consumes a `|` if the row is a valid table row.
    // In Djot the number of table cells don't have to match for in the table.
    // The different types are here to let the scanner take care of the detection
    // to avoid tree-sitter branching.
    // `header`, `separator`, and `row` are just different types of table rows.
    $._table_header_begin,
    $._table_separator_begin,
    $._table_row_begin,
    // `_table_row_end_newline` consumes the ending newline, and the text before
    // it that is in no cell, as in the verbatim of "|a|`b|".
    $._table_row_end_newline,
    // Continuation marker (consumes the `>`) emitted only on a block-quote line
    // of the same table: a row, the caption, or a blank line above the caption.
    // So any other line ends the table.
    $._table_continues,
    // A blank line without a `>` between the rows of a table and its caption.
    $._table_blank_line,
    // `_table_cell_end` consumes the ending `|`.
    $._table_cell_end,
    // A table caption contains only inline, and goes on as a paragraph does.
    $._table_caption_begin,
    $._table_caption_end,
    // The `{` that begins a block attribute (scans the entire attribute to avoid
    // excessive branching).
    $._block_attribute_begin,
    // A comment can be closed by a `%` or implicitly when the attribute closes at `}`.
    $._comment_end_marker,
    $._comment_close,
    // A newline inside a comment, so that every newline is a token of the scanner,
    // which keeps track of how a line begins.
    $._comment_newline,
    // Terminates a block attribute after its closing `}`.
    $._block_attribute_end,
    // Bridge to a block that goes on in an open block quote without a `>` before
    // it: a lazy line, or the content after a block attribute (`> {.c} more`).
    $._block_quote_lazy_continuation,

    // Inline elements.

    // Begins a standalone inline comment (consumes the `{`).
    $._inline_comment_begin,

    // Verbatim is handled externally to match a varying number of `,
    // and to close open verbatim when a paragraph ends with a blankline.
    $._verbatim_begin,
    $._verbatim_end,
    // Ends a verbatim at its backticks where a raw format follows them, such as
    // `{=html}`. Every other `{=` after a verbatim is text or begins a highlight.
    $._raw_inline_end,
    $._verbatim_content,

    // The different spans.
    // Begin is marked by a zero-width token and the end is the actual
    // ending token (such as `_}`).
    $._emphasis_mark_begin,
    $.emphasis_end,
    $._strong_mark_begin,
    $.strong_end,
    $._superscript_mark_begin,
    $.superscript_end,
    $._subscript_mark_begin,
    $.subscript_end,
    $._highlighted_mark_begin,
    $.highlighted_end,
    $._insert_mark_begin,
    $.insert_end,
    $._delete_mark_begin,
    $.delete_end,
    // Spans where the external scanner uses a zero-width begin marker
    // and parser the end token as ), } or ].
    $._parens_span_mark_begin,
    $._parens_span_end,
    $._curly_bracket_span_mark_begin,
    $._curly_bracket_span_end,
    $._square_bracket_span_mark_begin,
    $._square_bracket_span_end,

    // Zero-width gate that stops image early if `![` isn't closed by a `]`.
    // Also checks for "shorter element wins" precedence like `*![*](y)`
    $._image_open_check,

    // Zero-width gate that stops bracketed text, similarly to the image open check.
    $._bracketed_text_open_check,

    // Zero-width gate after the marker of a span, emitted only if something closes
    // the span.
    $._span_open_check,

    // Zero-width gate at the `{` of an attribute that comes after another one, or
    // after empty brackets.
    $._attribute_open_check,

    // Zero-width token before a `{` that begins the text of a line, but not that of a
    // block, whose attribute it would begin.
    $._line_start_check,

    // Consumes the `]` in a bracketed text and decrements the bracket counter data.
    $._square_bracket_span_text_close,

    // Consumes the `<` of an autolink, after a look at what's between it and the `>`.
    $._autolink_begin,

    // The label of a reference to a footnote, which begins right after its `[^` and
    // ends right before its `]`.
    $.reference_label,

    // Zero-width gate after a `[^` in text, which begins neither a reference to a
    // footnote nor the text of a link.
    $._text_bracket_check,

    // A signaling token that's used to signal that a fallback token should be scanned.
    // It's only output after a marker that the scanner has found to begin nothing.
    // It's used to notify the external scanner if we're in the fallback branch or in
    // if we're scanning a span. This so the scanner knows if the current element should
    // be stored on the stack or not.
    $._in_fallback,

    // Never valid and is only used to signal an internal scanner error.
    $._error,
  ],
});
