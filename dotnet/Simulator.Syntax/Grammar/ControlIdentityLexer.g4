// Data-only identity templates. No shell punctuation, whitespace or escaping.
lexer grammar ControlIdentityLexer;
VARIABLE: '$' NAME;
BRACED_VARIABLE: '{$' NAME '}';
LITERAL: [A-Za-z_0-9]+;
DOT: '.';
INVALID: .;
fragment NAME: [A-Za-z_] [A-Za-z_0-9]*;
