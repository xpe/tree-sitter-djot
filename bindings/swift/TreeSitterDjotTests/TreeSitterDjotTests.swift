import XCTest
import SwiftTreeSitter
import TreeSitterDjot

final class TreeSitterDjotTests: XCTestCase {
    func testCanLoadGrammar() throws {
        let parser = Parser()
        let language = Language(language: tree_sitter_djot())
        XCTAssertNoThrow(try parser.setLanguage(language),
                         "Error loading Djot grammar")
    }
}
