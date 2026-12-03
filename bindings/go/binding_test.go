package tree_sitter_djot_test

import (
	"testing"

	tree_sitter_djot "codeberg.org/treeman/tree-sitter-djot/bindings/go"
	tree_sitter "github.com/tree-sitter/go-tree-sitter"
)

func TestCanLoadGrammar(t *testing.T) {
	language := tree_sitter.NewLanguage(tree_sitter_djot.Language())
	if language == nil {
		t.Fatal("Error loading Djot grammar")
	}
	parser := tree_sitter.NewParser()
	defer parser.Close()
	if err := parser.SetLanguage(language); err != nil {
		t.Errorf("Error setting Djot grammar: %v", err)
	}
}
