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
            assert_eq!(node.kind(), "(", "{text}");
        }
    }

    /// A line that may end at the end of a file must not repeat there: the
    /// parse would never end, and would take more memory with each line.
    #[test]
    fn test_parse_ends_at_the_end_of_a_file() {
        use std::ops::ControlFlow;
        use std::time::{Duration, Instant};

        for text in [
            "-a--\nx\n",
            "-\n--\nx",
            "```\nx",
            "``` =html\nx",
            "> ```\n> x",
        ] {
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
            assert!(tree.is_some(), "the parse of {text:?} never ends");
        }
    }
}
