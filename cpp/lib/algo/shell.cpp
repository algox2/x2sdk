// Copyright (C) 2026 AlgoX2 Corp
//
// License: Apache
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Target: algo_lib (lib) -- Support library for all executables
// Exceptions: NO
// Source: cpp/lib/algo/shell.cpp
//
// This file is the one reader of a shell command line in the tree: it splits the line the
// way bash does into simple commands and returns each one's stage, the command it runs
// and its arguments: `timeout 600 abt -build`, `X=1 amc`, `git add -A && git commit` and
// `x=$(amc)` each run one.  The llrecipe citest and abt_md check a stage's options.  It
// reads enough of bash to find the commands, and reads the rest as text.

#include "include/algo.h"

// Return whether TEXT holds STR at index I.
static bool AtQ(strptr text, int i, strptr str) {
    return i <= text.n_elems && algo::StartsWithQ(algo::ch_RestFrom(text, i), str);
}

// Return whether C, the character after a word, ends the word where CTX, the innermost
// open entry of ReadCmdline's stack, is open: a blank or newline, one of ; & | ( ) < >,
// at which bash splits words, the ) that closes a $( ) among them, or the ` that closes
// a backquote substitution CTX, which bash finds before it reads the text inside.
// ReadCmdline reads the end of its text as a newline.
static bool WordEndQ(char c, char ctx) {
    return algo_lib::WhiteCharQ(c) || algo::FindChar(";&|()<>", c) >= 0 || (c == '`' && ctx == '`');
}

// Return whether C ends the bare delimiter word of a heredoc.
static bool DelimEndQ(char c) {
    return algo_lib::WhiteCharQ(c) || algo::FindChar(";&|<>()'\"`", c) >= 0;
}

// Read the heredoc operator that opens at TEXT[I] (<< or <<-, then a word, bare, quoted
// or escaped), append its delimiter to HEREDOC, after - for <<- or = for <<, then ' for
// a quoted or escaped word, whose body is plain text, or $ for a bare one, whose body
// bash expands, and return the length of the operator and its word.  An operator with no
// word returns 2 and adds no delimiter.
static int ReadHeredoc(strptr text, int i, algo::StringAry &heredoc) {
    int j = i + 2;
    bool tabs = j < text.n_elems && text.elems[j] == '-';
    j += tabs ? 1 : 0;
    while (j < text.n_elems && (text.elems[j] == ' ' || text.elems[j] == '\t')) {
        j++;
    }
    char q = j < text.n_elems ? text.elems[j] : 0;
    bool quoted = q == '\'' || q == '"';
    int beg = j + (quoted || q == '\\' ? 1 : 0);
    int end = beg;
    while (end < text.n_elems && (quoted ? text.elems[end] != q && text.elems[end] != '\n' : !DelimEndQ(text.elems[end]))) {
        end++;
    }
    bool ok = quoted ? end < text.n_elems && text.elems[end] == q : end > beg;
    if (ok) {
        ary_Alloc(heredoc) = tempstr() << (tabs ? "-" : "=") << (quoted || q == '\\' ? "'" : "$")
                                       << algo::ch_GetRegion(text, beg, end - beg);
    }
    return ok ? end + (quoted ? 1 : 0) - i : 2;
}

// Return the index of the newline that ends the body of the last heredoc of HEREDOC,
// whose bodies follow the newline at TEXT[I] in order, and empty HEREDOC.  Each body runs
// up to the line that is its delimiter exactly, after leading tabs under <<- (see
// ReadHeredoc), as bash ends it, so a body line " EOF" ends no <<EOF.  Append to BODIES
// the body of each heredoc whose delimiter is bare, since bash runs the substitutions
// in it, as in a double-quoted word.
static int SkipHeredoc(strptr text, int i, algo::StringAry &heredoc, algo::StringAry &bodies) {
    ind_beg(algo::StringAry_ary_curs, word, heredoc) {
        bool tabs = algo::StartsWithQ(word, "-");
        bool expand = algo::ch_GetRegion(word, 1, 1) == "$";
        strptr delim = algo::ch_RestFrom(word, 2);
        int bodybeg = i + 1;
        int bodyend = text.n_elems;
        bool found = false;
        while (i < text.n_elems && !found) {
            int beg = i + 1;
            while (tabs && beg < text.n_elems && text.elems[beg] == '\t') {
                beg++;
            }
            int j = beg;
            while (j < text.n_elems && text.elems[j] != '\n') {
                j++;
            }
            found = algo::ch_GetRegion(text, beg, j - beg) == delim;
            bodyend = found ? i + 1 : bodyend;
            i = j;
        }
        if (expand && bodyend > bodybeg) {
            ary_Alloc(bodies) = algo::ch_GetRegion(text, bodybeg, bodyend - bodybeg);
        }
    }ind_end;
    ary_RemoveAll(heredoc);
    return i;
}

// Return whether the (( at TEXT[I], or the $(( at TEXT[I], opens an arithmetic expression,
// as bash decides: the ) that matches the second ( is followed at once by another ).
// Else, as in $((1)+(2)), it is a $( ) or ( ) whose first command is a subshell.  An
// expression that TEXT leaves open counts as one.
static bool ArithQ(strptr text, int i) {
    int j = i + (text.elems[i] == '$' ? 3 : 2);
    int depth = 1;
    char q = 0;
    while (j < text.n_elems && depth > 0) {
        char c = text.elems[j];
        if (q != 0) {
            q = c == q ? 0 : q;
            j += q == '"' && c == '\\' ? 1 : 0;
        } else if (c == '\'' || c == '"') {
            q = c;
        } else if (c == '\\') {
            j++;
        } else {
            depth += c == '(' ? 1 : c == ')' ? -1 : 0;
        }
        j++;
    }
    return depth > 0 || (j < text.n_elems && text.elems[j] == ')');
}

// Return whether CMD, the text of a command so far, is `case WORD in`, after which
// bash reads the patterns of the case: words up to a ), joined by |.  WORD is one word as
// bash reads it, quotes and escapes kept, so case "a b" in has three.  CMD is tested in
// full only when it ends in the word in: the reader asks at every blank, and a test of
// each would make it quadratic in the words of a line; that test reads at most four words.
static bool CaseInQ(strptr cmd) {
    int n = cmd.n_elems;
    bool ret = n >= 7 && algo::EndsWithQ(cmd, "in") && algo_lib::WhiteCharQ(cmd.elems[n - 3]);
    int nword = 0;
    strptr first;
    int beg = 0;
    char q = 0;
    bool inword = false;
    for (int i = 0; ret && i <= n && nword <= 3; i++) {
        char c = i < n ? cmd.elems[i] : ' ';
        if (q != 0) {
            q = c == q ? 0 : q;
            i += q == '"' && c == '\\' ? 1 : 0;
        } else if (c == '\\') {
            inword = true;
            i++;
        } else if (c == '\'' || c == '"') {
            q = c;
            inword = true;
        } else if (algo_lib::WhiteCharQ(c)) {
            if (inword) {
                nword++;
                first = nword == 1 ? algo::ch_GetRegion(cmd, beg, i - beg) : first;
            }
            inword = false;
        } else {
            beg = inword ? beg : i;
            inword = true;
        }
    }
    return ret && nword == 3 && first == "case";
}

// Return the length of the redirection operator at TEXT[I] (>, 2>&1's >&, <<<, &>), or 0.
static int RedirLen(strptr text, int i) {
    int ret = 0;
    ind_beg(algo::Word_curs, op, strptr("<<< <<- &>> << <> <& &> >> >& >| < >")) {
        if (ret == 0 && AtQ(text, i, op)) {
            ret = op.n_elems;
        }
    }ind_end;
    return ret;
}

// Return whether WORD is all digits, the file descriptor of a redirection such as 2>.
static bool DigitsQ(strptr word) {
    bool ret = word.n_elems > 0;
    frep_(k, word.n_elems) {
        ret = ret && algo_lib::DigitCharQ(word.elems[k]);
    }
    return ret;
}

// Append to WORDS the words of simple command CMD, each as written, its quotes kept, and
// leave out each redirection: its operator, the descriptor before it and the word after
// it, so `amc -v 2>&1 >log` gives amc and -v.
static void ReadWords(strptr cmd, algo::StringAry &words) {
    tempstr word;
    bool inword = false;
    bool target = false;
    char q = 0;
    int n = cmd.n_elems;
    for (int i = 0; i <= n; i++) {
        char c = i < n ? cmd.elems[i] : ' ';
        int redir = q == 0 && i < n ? RedirLen(cmd, i) : 0;
        bool fd = redir > 0 && inword && DigitsQ(word);
        if (q != 0 && i < n) {
            word << c;
            q = c == (q == 'c' ? '\'' : q) ? 0 : q;
            if ((q == '"' || q == 'c') && c == '\\' && i + 1 < n) {
                word << cmd.elems[i + 1];
                i++;
            }
        } else if (c == '\\' && i + 1 < n) {
            word << c << cmd.elems[i + 1];
            inword = true;
            i++;
        } else if (c == '$' && i + 1 < n && cmd.elems[i + 1] == '\'') {
            // ANSI-C quoting, $'...', in which a backslash escapes a quote
            q = 'c';
            word << "$'";
            inword = true;
            i++;
        } else if (c == '\'' || c == '"') {
            q = c;
            word << c;
            inword = true;
        } else if (algo_lib::WhiteCharQ(c) || redir > 0) {
            if (inword && !target && !fd) {
                ary_Alloc(words) = word;
            }
            target = redir > 0 || (target && !inword);
            word = "";
            inword = false;
            i += redir > 0 ? redir - 1 : 0;
        } else {
            word << c;
            inword = true;
        }
    }
}

// Return WORD with its quotes and escapes removed, the text bash passes to a command.
static tempstr Unquote(strptr word) {
    tempstr ret;
    char q = 0;
    int n = word.n_elems;
    for (int i = 0; i < n; i++) {
        char c = word.elems[i];
        char next = i + 1 < n ? word.elems[i + 1] : 0;
        if (q == '\'') {
            q = c == q ? 0 : q;
            ret << (c == '\'' ? strptr() : algo::ch_GetRegion(word, i, 1));
        } else if (q == '"' && c == '\\' && algo::FindChar("\"\\$`", next) >= 0) {
            ret << next;
            i++;
        } else if (q == '"') {
            q = c == q ? 0 : q;
            ret << (c == '"' ? strptr() : algo::ch_GetRegion(word, i, 1));
        } else if (c == '\'' || c == '"') {
            q = c;
        } else if (c == '\\' && i + 1 < n) {
            ret << next;
            i++;
        } else {
            ret << c;
        }
    }
    return ret;
}

// Return the words of WORDS from index FROM on, joined by blanks.
static tempstr JoinWords(algo::StringAry &words, int from) {
    tempstr ret;
    for (int k = from; k < ary_N(words); k++) {
        ret << (k > from ? " " : "") << ary_qFind(words, k);
    }
    return ret;
}

// Return the options of command WORD that take the next word as their argument, each
// with a blank before and after it, when WORD runs the command after its options, as in
// `timeout -s KILL 600 abt`; return "" for a command that runs no command.
static strptr WrapperOpts(strptr word) {
    strptr ret;
    if (word == "timeout") {
        ret = " -s -k --signal --kill-after ";
    } else if (word == "env") {
        ret = " -u -C -S --unset --chdir --split-string ";
    } else if (word == "time") {
        ret = " -f -o ";
    } else if (word == "nice") {
        ret = " -n --adjustment ";
    } else if (word == "exec") {
        ret = " -a ";
    } else if (word == "stdbuf") {
        ret = " -i -o -e ";
    } else if (word == "sudo") {
        ret = " -u -g -h -p -C -D -U -r -t ";
    } else if (word == "xargs") {
        ret = " -I -n -P -d -L -a -E -s --max-args --max-procs --delimiter --arg-file ";
    } else if (word == "nohup" || word == "command") {
        ret = " ";
    }
    return ret;
}

// Return whether WORD is an option or a duration (600, 1.5m), which a wrapper skips.
static bool WrapperArgQ(strptr word) {
    bool digits = word.n_elems > 0;
    frep_(k, word.n_elems) {
        char c = word.elems[k];
        bool unit = k == word.n_elems - 1 && k > 0 && algo::FindChar("smhd", c) >= 0;
        digits = digits && (algo_lib::DigitCharQ(c) || c == '.' || unit);
    }
    return algo::StartsWithQ(word, "-") || digits;
}

// Return whether WORD is a variable assignment, NAME=VALUE or NAME+=VALUE, NAME being a
// variable or an array element, as a[1] or a[$i].
static bool AssignQ(strptr word) {
    int eq = algo::FindChar(word, '=');
    eq -= eq > 1 && word.elems[eq - 1] == '+' ? 1 : 0;
    int sub = eq > 1 && word.elems[eq - 1] == ']' ? algo::FindChar(algo::ch_FirstN(word, eq), '[') : -1;
    int name = sub > 0 ? sub : eq;
    bool ret = name > 0 && !algo_lib::DigitCharQ(word.elems[0]);
    frep_(k, name > 0 ? name : 0) {
        ret = ret && algo_lib::IdentCharQ(word.elems[k]);
    }
    return ret;
}

// Return whether WORD is in the blank-separated list LIST.
static bool InListQ(strptr list, strptr word) {
    return algo::FindStr(tempstr() << " " << list << " ", tempstr() << " " << word << " ") >= 0;
}

// Return whether a [[ after CMD, the text of a command so far, leads a test: CMD is empty
// or ends in a keyword after which a command begins (if, !, while, then, ...).
static bool TestStartQ(strptr cmd) {
    strptr rest = algo::Trimmed(cmd);
    return rest == "" || InListQ("! if while until elif then do else time {", algo::Pathcomp(rest, " RR"));
}

// Return the index in WORDS of the command line that WORDS[I] runs when it is bash or sh
// with -c (bash -lc 'amc -v'), or -1.
static int GetShellBody(algo::StringAry &words, int i) {
    tempstr bare(Unquote(ary_qFind(words, i)));
    strptr shell = algo::Pathcomp(bare, "/RR");
    bool cflag = false;
    int j = i + 1;
    while ((shell == "bash" || shell == "sh") && j < ary_N(words) && algo::FindChar("-+", ary_qFind(words, j).ch_elems[0]) >= 0) {
        strptr opt = ary_qFind(words, j);
        cflag = cflag || (opt.elems[0] == '-' && !algo::StartsWithQ(opt, "--") && algo::FindChar(opt, 'c') >= 0);
        j += InListQ("-o +o -O +O", opt) ? 2 : 1;
    }
    return cflag && j < ary_N(words) ? j : -1;
}

// Return where wrapper option word OPT takes its argument, when the options of the
// wrapper that take one are OPTS (see WrapperOpts): the index in OPT where an attached
// argument begins, the length of OPT when the next word is the argument, or -1 when OPT
// takes none.  A cluster of short options reads letter by letter, and the first letter
// that takes an argument takes the rest of the word, or the next word when it ends the
// word: sudo -iu root, xargs -rI {}.  A long option takes the text after its =.
static int GetOptArg(strptr opts, strptr opt) {
    int ret = -1;
    if (algo::StartsWithQ(opt, "--")) {
        int eq = algo::FindChar(opt, '=');
        ret = eq > 0 ? eq + 1 : InListQ(opts, opt) ? opt.n_elems : -1;
    } else if (algo::StartsWithQ(opt, "-")) {
        for (int k = 1; k < opt.n_elems && ret < 0; k++) {
            ret = InListQ(opts, tempstr() << "-" << opt.elems[k]) ? k + 1 : -1;
        }
    }
    return ret;
}

// Return whether the options of the command builtin, WORDS from index I on, hold -v or -V
// (alone or in a cluster such as -pv), with which command prints how bash would run its
// argument and runs nothing.
static bool CommandQueryQ(algo::StringAry &words, int i) {
    bool ret = false;
    for (int k = i; k < ary_N(words) && algo::StartsWithQ(ary_qFind(words, k), "-") && ary_qFind(words, k) != "--"; k++) {
        strptr opt = ary_qFind(words, k);
        ret = ret || algo::FindChar(opt, 'v') >= 0 || algo::FindChar(opt, 'V') >= 0;
    }
    return ret;
}

// Return whether wrapper option word OPT, whose argument begins at index AT (see
// GetOptArg), is env's -S or --split-string, whose argument is a command line.
static bool SplitStringQ(strptr opt, int at) {
    return algo::StartsWithQ(opt, "--split-string") || (!algo::StartsWithQ(opt, "--") && at > 0 && opt.elems[at - 1] == 'S');
}

// Append to STAGES the stage of simple command CMD: its words (see ReadWords) after the
// shell keywords, variable assignments and wrapper commands (with their options and
// duration) that lead it, the command word with its quotes and escapes removed, as bash
// runs it ("acr", 'acr' and \acr run acr), and its arguments as written.  A command line
// the stage hands to a shell, the body of bash -c or sh -c, eval, watch or env -S, goes
// to TEXTS to be read in turn; bash -c among the arguments of another command
// (ssh <host> -- bash -c '...') adds its body too.  A command that for, case, select or
// (( leads adds nothing, nor does command -v or -V, which runs nothing; function NAME is
// skipped, so the body after it reads as the commands it runs.
static void AddStage(strptr cmd, algo::StringAry &texts, algo::StringAry &stages) {
    algo::StringAry words;
    ReadWords(cmd, words);
    int n = ary_N(words);
    bool stop = false;
    int i = 0;
    while (i < n && !stop) {
        strptr word = ary_qFind(words, i);
        tempstr bare(Unquote(word));
        strptr base = algo::Pathcomp(bare, "/RR");
        strptr opts = WrapperOpts(base);
        int body = GetShellBody(words, i);
        if (InListQ("for case select", word) || algo::StartsWithQ(word, "((")) {
            stop = true;
        } else if (word == "function") {
            i += 2;
        } else if (InListQ("if then else elif do while until ! { } fi done esac", word) || AssignQ(word)) {
            i++;
        } else if (body >= 0) {
            ary_Alloc(texts) = Unquote(ary_qFind(words, body));
            stop = true;
        } else if (base == "eval" || base == "watch") {
            int j = i + 1;
            while (j < n && algo::StartsWithQ(ary_qFind(words, j), "-")) {
                j += InListQ("-n --interval", ary_qFind(words, j)) ? 2 : 1;
            }
            tempstr line;
            for (int k = j; k < n; k++) {
                line << (k > j ? " " : "") << Unquote(ary_qFind(words, k));
            }
            if (j < n) {
                ary_Alloc(texts) = line;
            }
            stop = true;
        } else if (base == "command" && CommandQueryQ(words, i + 1)) {
            stop = true;
        } else if (opts != "") {
            i++;
            while (i < n && !stop && WrapperArgQ(ary_qFind(words, i))) {
                strptr opt = ary_qFind(words, i);
                int at = GetOptArg(opts, opt);
                bool next = at == opt.n_elems;
                if (base == "env" && at >= 0 && SplitStringQ(opt, at) && (!next || i + 1 < n)) {
                    strptr arg = next ? strptr(ary_qFind(words, i + 1)) : algo::ch_RestFrom(opt, at);
                    tempstr rest(JoinWords(words, i + (next ? 2 : 1)));
                    ary_Alloc(texts) = tempstr() << Unquote(arg) << (rest != "" ? " " : "") << rest;
                    stop = true;
                }
                i += next ? 2 : 1;
            }
        } else {
            tempstr rest(JoinWords(words, i + 1));
            ary_Alloc(stages) = tempstr() << bare << (rest != "" ? " " : "") << rest;
            int k = i + 1;
            while (k < n && body < 0) {
                body = GetShellBody(words, k);
                k++;
            }
            if (body >= 0) {
                ary_Alloc(texts) = Unquote(ary_qFind(words, body));
            }
            stop = true;
        }
    }
}

// Read command line TEXT into STAGES (see AddStage), and the command lines its stages
// hand to a shell into TEXTS.  The line splits at ; & | ( ) and newlines outside quotes,
// a redirection such as 2>&1 excepted.  STACK holds the open quotes, substitutions and
// expansions, and FRAMES the text of each command one interrupts: the text of a $( ), `
// or <( ) reads as commands wherever it opens, inside double quotes too, up to the ) or
// ` that closes it, and leaves the word x in the command around it, so a quote inside a
// substitution, as in git commit -m "$(cat <<'EOF' ...)", closes nothing outside it.  The
// text of an expansion, a parameter ${ } (stack {) or an arithmetic expression $(( )) or
// (( )) (stack A or B, and p for each ( inside one), holds no command, but a substitution
// inside it reads as commands: ${X:-$(acr x)} and $(( $(acr x) + 1 )) run acr.  A ${ }
// leaves $x, a variable, in the command around it, a $(( )) the word x, and a (( )) the
// word ((, which leads a command that runs nothing; so 1<<3 in an expression opens no
// heredoc, and the # of ${#X} no comment.  A heredoc's body is skipped up to its
// delimiter line; the body of a heredoc whose delimiter is bare goes to BODIES, to be read
// in turn with BODY set: as text, the stack's first entry h, in which a substitution runs
// as it does inside double quotes and a " is plain text.  A here-string, <<< and its
// word, is a redirection.  The patterns of a case, after `case WORD in` and after each ;; ;& or
// ;;& up to the ) that ends them, are words, so amc|abt) runs neither; esac ends them.
// An array assignment's ( ) (stack r), as in x=(amc acr), holds words and leaves the
// word x, and a backslash-newline is deleted, as bash does.  In $'...' (stack c) a
// backslash escapes the next character, \' included.  Between the [[ that leads a command
// and its ]] (stack t), ( ) | & < > are words of the test, as in [[ $x =~ ^(amc|abt)$ ]];
// a newline is a blank, as bash reads it, and a ; ends the test, which bash refuses; a
// substitution in the test reads as commands, so its ; or newline ends only its own
// command.  A [[, a ]] and an esac count only as whole words, followed by what ends a word
// where they stand (WordEndQ): [[ -n $x ]]>log ends the test and ]]x is a word of it, and
// the ` that closes the substitution a test stands in ends the test, as in `[[ -n $x ]]`.
// An unquoted # that begins a word (a\ #b holds none) opens a comment, which ends at the
// end of its line or, inside a backquote substitution, at the ` that closes it; a quote in
// the comment's prose, as in # don't, opens nothing.  The end of TEXT reads as a newline.
static void ReadCmdline(strptr text, bool body, algo::StringAry &texts, algo::StringAry &bodies, algo::StringAry &stages) {
    algo::StringAry heredoc;
    algo::StringAry frames;
    tempstr cur;
    tempstr stack(body ? "h" : "");
    bool escaped = false;// the step before appended an escape pair, as the blank of a\ #b
    bool pattern = false;// reading the patterns of a case
    int ncase = 0;// cases open
    int n = text.n_elems;
    int i = 0;
    while (i <= n) {
        char c = i < n ? text.elems[i] : '\n';
        char ctx = ch_N(stack) > 0 ? stack.ch_elems[ch_N(stack) - 1] : 0;
        char next = i + 1 < n ? text.elems[i + 1] : 0;
        char prev = i > 0 ? text.elems[i - 1] : 0;
        char last = ch_N(cur) > 0 ? cur.ch_elems[ch_N(cur) - 1] : ' ';
        bool wordstart = (last == ' ' || last == '\t') && !escaped;
        bool expansion = ctx == '{' || ctx == 'A' || ctx == 'B' || ctx == 'p' || ctx == 'r';
        bool dq = ctx == '"' || ctx == 'h';// double-quoted text, or a heredoc body
        bool test = ctx == 't';// between the [[ and ]] of this command
        // the entry the test is open in, whose closer ends a word as a blank does
        char outer = test && ch_N(stack) > 1 ? stack.ch_elems[ch_N(stack) - 2] : ctx;
        char after = i + 2 < n ? text.elems[i + 2] : '\n';// the character after a [[ or ]] here
        escaped = false;
        bool open = (c == '`' && ctx != '`') || (c == '$' && next == '(')
            || ((c == '<' || c == '>') && next == '(' && !dq && !expansion);
        bool close = (c == ')' && ctx == '$') || (c == '`' && ctx == '`');
        if (ctx == 'h' && i == n) {
            // the end of a heredoc body, which is text and runs no command
        } else if (ctx == 'c' && c == '\'') {
            stack.ch_n--;
            cur << c;
        } else if (ctx == 'c' && c == '\\' && i + 1 < n) {
            cur << c << next;
            i++;
        } else if (ctx == 'c' && i < n) {
            cur << c;
        } else if ((ctx == '\'' || ctx == '"') && c == ctx) {
            stack.ch_n--;
            cur << c;
        } else if (ctx == '\'' && i < n) {
            cur << c;
        } else if (dq && c == '\\' && i + 1 < n) {
            cur << c << next;
            i++;
        } else if ((AtQ(text, i, "$((") || (!dq && !expansion && AtQ(text, i, "(("))) && ArithQ(text, i)) {
            ary_Alloc(frames) = cur;
            cur = "";
            stack << (c == '$' ? 'A' : 'B');
            i += c == '$' ? 2 : 1;
        } else if (AtQ(text, i, "${")) {
            ary_Alloc(frames) = cur;
            cur = "";
            stack << '{';
            i++;
        } else if ((ctx == '{' && c == '}') || ((ctx == 'A' || ctx == 'B') && c == ')' && next == ')') || (ctx == 'r' && c == ')')) {
            cur = ary_qLast(frames);
            cur << (ctx == '{' ? "$x" : ctx == 'A' || ctx == 'r' ? "x" : "((");
            ary_RemoveLast(frames);
            stack.ch_n--;
            i += ctx == '{' || ctx == 'r' ? 0 : 1;
        } else if (expansion && c == '(' && !open) {
            stack << 'p';
            cur << c;
        } else if (ctx == 'p' && c == ')') {
            stack.ch_n--;
            cur << c;
        } else if (dq && !open && i < n) {
            cur << c;
        } else if (c == '\\' && i + 1 < n) {
            cur << (next == '\n' ? strptr() : algo::ch_GetRegion(text, i, 2));
            escaped = next != '\n';
            i++;
        } else if (expansion && !open && c != '\'' && c != '"') {
            cur << c;
        } else if (c == '#' && wordstart) {
            int j = i;
            while (j < n && text.elems[j] != '\n' && !(ctx == '`' && text.elems[j] == '`')) {
                j++;
            }
            i = j - 1;
        } else if (c == '$' && next == '\'') {
            stack << 'c';
            cur << c << next;
            i++;
        } else if (c == '\'' || c == '"') {
            stack << c;
            cur << c;
        } else if (test && wordstart && AtQ(text, i, "]]") && WordEndQ(after, outer)) {
            stack.ch_n--;
            cur << "]]";
            i++;
        } else if (test && !open && algo::FindChar("&|()<>", c) >= 0) {
            cur << c;
        } else if (test && c == '\n') {
            cur << ' ';
        } else if (!test && wordstart && AtQ(text, i, "[[") && WordEndQ(after, ctx) && TestStartQ(cur)) {
            stack << 't';
            cur << "[[";
            i++;
        } else if (AtQ(text, i, "<<<")) {
            // a here-string: its word follows, read as any other word
            cur << "<<<";
            i += 2;
        } else if (AtQ(text, i, "<<")) {
            int len = ReadHeredoc(text, i, heredoc);
            cur << algo::ch_GetRegion(text, i, len);
            i += len - 1;
        } else if ((c == '&' && (prev == '<' || prev == '>' || next == '>')) || (c == '|' && prev == '>')) {
            cur << c;
        } else if (c == '(' && last == '=' && !wordstart) {
            ary_Alloc(frames) = cur;
            cur = "";
            stack << 'r';
        } else if (ncase > 0 && algo::Trimmed(cur) == "esac" && WordEndQ(c, ctx)) {
            pattern = false;
            ncase--;
            cur = "";
            i--;
        } else if (pattern && algo::FindChar("|()\n", c) >= 0) {
            pattern = c != ')';
            cur = c == ')' ? tempstr() : cur;
        } else if (!pattern && ncase > 0 && c == ';' && (next == ';' || next == '&')) {
            AddStage(cur, texts, stages);
            cur = "";
            pattern = true;
            i += AtQ(text, i, ";;&") ? 2 : 1;
        } else if (!pattern && (algo_lib::WhiteCharQ(c) || c == ';') && CaseInQ(cur)) {
            pattern = true;
            ncase++;
            cur = "";
        } else if (open) {
            ary_Alloc(frames) = cur;
            cur = "";
            stack << (c == '`' ? '`' : '$');
            i += c == '`' ? 0 : 1;
        } else if (close) {
            AddStage(cur, texts, stages);
            cur = ary_qLast(frames);
            cur << "x";
            ary_RemoveLast(frames);
            stack.ch_n--;
        } else if (algo::FindChar(";&|\n()", c) >= 0) {
            if (c == '(') {
                stack << '(';
            } else if ((c == ')' && ctx == '(') || test) {
                stack.ch_n--;
            }
            AddStage(cur, texts, stages);
            cur = "";
            if (c == '\n') {
                i = SkipHeredoc(text, i, heredoc, bodies);
            }
        } else {
            cur << c;
        }
        i++;
    }
    // a substitution left open at the end leaves the commands it interrupted unread; the
    // first frame of a heredoc body is the body's text
    while (ary_N(frames) > (body ? 1 : 0)) {
        AddStage(ary_qLast(frames), texts, stages);
        ary_RemoveLast(frames);
    }
}

// Append to STAGES the stage of each simple command that shell command line TEXT runs:
// the command word, its quotes and escapes removed, and its arguments, as written, joined
// by blanks, after the shell keywords, variable assignments and wrappers (sudo, env, exec,
// nice, nohup, stdbuf, time, timeout, xargs, command) and their options that lead it, and
// without its redirections.  The commands of a $( ), ` ` or <( ) substitution, wherever
// it stands, inside ${ } and $(( )) too, come before the command around it, which holds
// a word in its place; the commands of a line handed to a shell (bash -c, sh -c, eval,
// watch, env -S) follow those of TEXT, and the commands of the substitutions in the body
// of a heredoc with a bare delimiter follow those.  `X=1 timeout 600 amc -v 2>&1 | tail`
// gives "amc -v" and "tail".  A caller takes the first word of a stage as the command it
// runs.
void algo::GetShellStages(strptr text, algo::StringAry &stages) {
    algo::StringAry texts;
    algo::StringAry bodies;
    ary_Alloc(texts) = text;
    // texts and bodies grow while they are read, so read them by index; each text or body
    // read from one is shorter
    int k = 0;
    int b = 0;
    while (k < ary_N(texts) || b < ary_N(bodies)) {
        bool body = k == ary_N(texts);
        tempstr line(body ? ary_qFind(bodies, b++) : ary_qFind(texts, k++));
        ReadCmdline(line, body, texts, bodies, stages);
    }
}
