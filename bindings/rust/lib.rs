//! This crate provides Djot language support for the [tree-sitter] parsing library.
//!
//! Typically, you will use the [`LANGUAGE`] constant to add this language to a
//! tree-sitter [`Parser`], and then use the parser to parse some code:
//!
//! ```
//! let code = r#"
//! "#;
//! let mut parser = tree_sitter::Parser::new();
//! let language = tree_sitter_djot::LANGUAGE;
//! parser
//!     .set_language(&language.into())
//!     .expect("Error loading Djot parser");
//! let tree = parser.parse(code, None).unwrap();
//! assert!(!tree.root_node().has_error());
//! ```
//!
//! [`Parser`]: https://docs.rs/tree-sitter/0.27.2/tree_sitter/struct.Parser.html
//! [tree-sitter]: https://tree-sitter.github.io/

use tree_sitter_language::LanguageFn;

unsafe extern "C" {
    fn tree_sitter_djot() -> *const ();
}

/// The tree-sitter [`LanguageFn`] for this grammar.
pub const LANGUAGE: LanguageFn = unsafe { LanguageFn::from_raw(tree_sitter_djot) };

/// The content of the [`node-types.json`] file for this grammar.
///
/// [`node-types.json`]: https://tree-sitter.github.io/tree-sitter/using-parsers/6-static-node-types
pub const NODE_TYPES: &str = include_str!("../../src/node-types.json");

#[cfg(with_highlights_query)]
/// The syntax highlighting query for this grammar.
pub const HIGHLIGHTS_QUERY: &str = include_str!("../../queries/highlights.scm");

#[cfg(with_injections_query)]
/// The language injection query for this grammar.
pub const INJECTIONS_QUERY: &str = include_str!("../../queries/injections.scm");

#[cfg(with_locals_query)]
/// The local variable query for this grammar.
pub const LOCALS_QUERY: &str = include_str!("../../queries/locals.scm");

#[cfg(with_tags_query)]
/// The symbol tagging query for this grammar.
pub const TAGS_QUERY: &str = include_str!("../../queries/tags.scm");

#[cfg(test)]
mod tests {
    #[test]
    fn test_can_load_grammar() {
        let mut parser = tree_sitter::Parser::new();
        parser
            .set_language(&super::LANGUAGE.into())
            .expect("Error loading Djot parser");
    }

    /// A verbatim without closing backticks ends with its paragraph, also where a file
    /// ends without a line end. A corpus case has one.
    #[test]
    fn test_unclosed_verbatim_ends_with_the_file() {
        let mut parser = tree_sitter::Parser::new();
        parser
            .set_language(&super::LANGUAGE.into())
            .expect("Error loading Djot parser");
        for text in ["a `b", "- a `b", "> a `b\n> c"] {
            let tree = parser.parse(text, None).unwrap();
            assert!(
                !tree.root_node().has_error(),
                "{text:?}: {}",
                tree.root_node().to_sexp()
            );
        }
    }

    /// An editor may look up the bracket at a position by an empty range, as
    /// Helix does. A zero-width token at that position must not hide it.
    #[test]
    fn test_empty_range_finds_bracket_after_opening_marker() {
        let mut parser = tree_sitter::Parser::new();
        parser
            .set_language(&super::LANGUAGE.into())
            .expect("Error loading Djot parser");
        for text in [
            "_(a)_",
            "*(a)*",
            "^(a)^",
            "~(a)~",
            "{=(a)=}",
            "{+(a)+}",
            "{-(a)-}",
            "[(a)](b)",
            "[(a)]{.b}",
            "![(a)](b)",
        ] {
            let tree = parser.parse(text, None).unwrap();
            let at = text.find('(').unwrap();
            let node = tree.root_node().descendant_for_byte_range(at, at).unwrap();
            assert_eq!(node.kind(), "text", "{text}");
        }
        // Without a url, the `)` is right after the marker.
        let tree = parser.parse("[a]()", None).unwrap();
        let node = tree.root_node().descendant_for_byte_range(4, 4).unwrap();
        assert_eq!(node.kind(), ")");
    }

    /// Whether a parse of `text` ends within a second. A parse that never ends
    /// takes more and more memory, so this stops it.
    fn parse_ends(text: &str) -> bool {
        use std::ops::ControlFlow;
        use std::time::{Duration, Instant};

        let mut parser = tree_sitter::Parser::new();
        parser
            .set_language(&super::LANGUAGE.into())
            .expect("Error loading Djot parser");
        let start = Instant::now();
        let mut stop = |_: &tree_sitter::ParseState| {
            if start.elapsed() > Duration::from_secs(1) {
                ControlFlow::Break(())
            } else {
                ControlFlow::Continue(())
            }
        };
        let tree = parser.parse_with_options(
            &mut |at, _| text.as_bytes().get(at..).unwrap_or_default(),
            None,
            Some(tree_sitter::ParseOptions::new().progress_callback(&mut stop)),
        );
        tree.is_some()
    }

    /// A line that may end at the end of a file must not repeat there: the
    /// parse would never end, and would take more memory with each line.
    #[test]
    fn test_parse_ends_at_the_end_of_a_file() {
        for text in [
            "-a--\nx\n",
            "-\n--\nx",
            "```\nx",
            "``` =html\nx",
            "> ```\n> x",
        ] {
            assert!(parse_ends(text), "the parse of {text:?} never ends");
        }
    }

    /// A paragraph is often one long line. The scanner looks up the column of
    /// few tokens only, because the lexer may have to walk from the start of the
    /// line for it. If it did so for each token, the parse of each of these
    /// texts would take several seconds.
    #[test]
    fn test_parse_of_a_long_line_ends_in_time() {
        for (start, unit) in [
            ("", "read_text_file "),
            ("_an open mark, and then ", "plain words "),
            ("_an open mark, and then\n", "plain words "),
            ("- item\n\n  ", "read_text_file "),
        ] {
            let text = format!("{start}{}\n", unit.repeat((64 << 10) / unit.len()));
            assert!(parse_ends(&text), "the parse of {start:?} and many of {unit:?} takes over a second");
        }
    }

    /// A paragraph may have many markers that nothing closes, such as that of
    /// `~100`. The scanner looks for a closing marker of each kind once, and keeps
    /// what it finds until the paragraph ends. If it read to the end of the
    /// paragraph at each marker, the parse of each of these texts would take
    /// several seconds.
    #[test]
    fn test_parse_of_many_unclosed_markers_ends_in_time() {
        for (start, unit, end) in [
            ("", "about ~100 files and ", ""),
            ("", "about ~100 files and ", "<https://a.b/c>"),
            ("{+", "about ~100 files and ", "+}"),
            ("", "*a ", ""),
            ("", "{*a ", ""),
        ] {
            let text = format!("{start}{}{end}\n", unit.repeat((64 << 10) / unit.len()));
            assert!(
                parse_ends(&text),
                "the parse of {start:?}, many of {unit:?}, and {end:?} takes over a second"
            );
        }
    }

    /// Random texts of markup, which reach parser states that texts written by
    /// hand don't. Each run parses the same texts.
    #[test]
    fn test_parse_of_random_markup_ends() {
        #[rustfmt::skip]
        const PARTS: [&str; 72] = [
            "-", "--", "---", "- ", "-\n", "---\n", "--- toml\n", "\n---", "*", "***", "* ", "+ ",
            "1. ", "a) ", "(i) ", "- [ ] ", ": ", ":", ":::", "::: x\n", ":::\n", "```", "``` rs\n",
            "```\n", "``` =html\n", "`", "``", "$`", "$$`", "~~~\n", "> ", ">", ">\n", "> > ", "# ",
            "## ", "| ", "|", "| a |", "|---|", "|:-:|\n", "^ ", "[^n]", "[^n]: ", "[a]", "[a]: ",
            "[", "]", "(", ")", "](", "![", "{", "}", "{.c}", "{#i}\n", "{% ", " %}", "_", "^", "~",
            "<", ">", "\\", "\n", "\n\n", " ", "\t", "a", "word", "TODO", "é",
        ];
        // Xorshift, so that the test needs no crate.
        let mut state: u64 = 88_172_645_463_325_252;
        let mut next = |n: usize| {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            (state >> 11) as usize % n
        };
        for _ in 0..20_000 {
            let mut text = String::new();
            for _ in 0..=next(14) {
                text.push_str(PARTS[next(PARTS.len())]);
            }
            if next(2) == 0 {
                text.push('\n');
            }
            assert!(parse_ends(&text), "the parse of {text:?} never ends");
        }
    }
}
