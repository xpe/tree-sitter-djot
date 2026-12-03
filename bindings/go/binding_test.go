package tree_sitter_djot_test

import (
	"testing"

	tree_sitter "github.com/tree-sitter/go-tree-sitter"
	tree_sitter_djot "codeberg.org/treeman/tree-sitter-djot/bindings/go"
)

func TestCanLoadGrammar(t *testing.T) {
	language := tree_sitter.NewLanguage(tree_sitter_djot.Language())
	if language == nil {
		t.Errorf("Error loading Djot grammar")
	}
}
