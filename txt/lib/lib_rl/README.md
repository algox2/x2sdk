## lib_rl - Line editor for interactive tools: history, search and completion
<a href="#lib_rl"></a>
The editor binds the emacs keys.  A word is a run of letters, digits and bytes of
UTF-8 characters; every other byte (a blank, a colon, a parenthesis) ends one.
The word keys skip such bytes, then the word: M-b and M-f move, M-d and M-DEL (and
C-w) kill, and M-c, M-u and M-l capitalize, uppercase and lowercase the word after
the cursor and leave the cursor at its end.
