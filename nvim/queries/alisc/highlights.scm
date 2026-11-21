; keywords
["tmpl" "cmd" "alias"] @keyword

; block keywords
["desc" "run" "exec" "args" "optargs" "requires"] @keyword.function

; requirement kinds
["file" "env" "bin"] @type

(meta key: _ @keyword)
(meta value: (string) @string)

; comments
(comment) @comment

; strings
(string) @string

; numbers
(number) @number

; names
(identifier) @variable

; template names -> constant
(template name: (identifier) @constant)

; command names -> function
(command_block name: (identifier) @function)
(command_shortcut name: (identifier) @function)

; alias names -> label
(alias name: (identifier) @label)

; alias targets -> function
(alias target: (dotted_ident) @function)

; template used in `run`
(shell template: (identifier) @constant)

; punctuation
["{" "}" ":" ","] @punctuation.bracket
(dotted_ident ".") @punctuation.delimiter
