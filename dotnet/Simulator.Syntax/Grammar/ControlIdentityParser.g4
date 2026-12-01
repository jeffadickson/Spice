parser grammar ControlIdentityParser;
options { tokenVocab=ControlIdentityLexer; }
template: part+ EOF;
part: VARIABLE | BRACED_VARIABLE | LITERAL | DOT;
// A leading identifier avoids treating a substituted numeric literal as data.
// Hierarchical suffixes may be numeric, as in an original subcircuit node.
identity: {char.IsAsciiLetter(TokenStream.LT(1).Text[0]) || TokenStream.LT(1).Text[0]=='_'}? LITERAL (DOT LITERAL)* EOF;
