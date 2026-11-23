// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2018-2019 NYSE | Intercontinental Exchange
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: atf_unit (exe) -- Unit tests (see unittest table)
// Exceptions: yes
// Source: cpp/atf_unit/string.cpp
//

#include "include/atf_unit.h"


// -----------------------------------------------------------------------------

// Select numbered separators, and check both sides and chained expressions:
// 1. Check that L/R selectors return each side of the first or last separator.
// 2. Check that selectors 2 through 9 select each occurrence from the left.
// 3. Check that missing occurrences reach the end, including empty input.
// 4. Chain numeric and directional selectors, and check that each uses its slice.
void atf_unit::unittest_algo_lib_Pathcomp() {
    vrfyeq_(Pathcomp("abcxdefxghi", "xLL"), "abc");
    vrfyeq_(Pathcomp("abcxdefxghi", "xLR"), "defxghi");
    vrfyeq_(Pathcomp("abcxdefxghi", "xRL"), "abcxdef");
    vrfyeq_(Pathcomp("abcxdefxghi", "xRR"), "ghi");
    vrfyeq_(Pathcomp("abcxdefxghi", "x2L"), "abcxdef");
    vrfyeq_(Pathcomp("abcxdefxghi", "x2R"), "ghi");
    strptr s = "0x1x2x3x4x5x6x7x8x9";
    for (int n = 2; n <= 9; n++) {
        tempstr expr_left;
        expr_left << "x" << n << "L";
        tempstr expr_right;
        expr_right << "x" << n << "R";
        vrfyeq_(Pathcomp(s, expr_left), FirstN(s, n * 2 - 1));
        vrfyeq_(Pathcomp(s, expr_right), RestFrom(s, n * 2));
        vrfyeq_(Pathcomp("abc", expr_left), "abc");
        vrfyeq_(Pathcomp("abc", expr_right), "");
        vrfyeq_(Pathcomp("", expr_left), "");
        vrfyeq_(Pathcomp("", expr_right), "");
    }
    vrfyeq_(Pathcomp("abcxdefxghi", "x3L"), "abcxdefxghi");
    vrfyeq_(Pathcomp("abcxdefxghi", "x3R"), "");
    vrfyeq_(Pathcomp("xxabc", "x2L"), "x");
    vrfyeq_(Pathcomp("xxabc", "x2R"), "abc");
    vrfyeq_(Pathcomp("abcxx", "x2L"), "abcx");
    vrfyeq_(Pathcomp("abcxx", "x2R"), "");
    vrfyeq_(Pathcomp(s, "x2Rx2L"), "2x3");
    vrfyeq_(Pathcomp(s, "x2RxRL"), "2x3x4x5x6x7x8");
    vrfyeq_(Pathcomp(s, "xLRx2L"), "1x2");
    vrfyeq_(Pathcomp(s, "x2LxLR"), "1");
    vrfyeq_(Pathcomp(s, "x9Rx2R"), "");
    vrfyeq_(Pathcomp("abc", "xRL"), "");
    vrfyeq_(Pathcomp("abc", "xRR"), "abc");
    vrfyeq_(Pathcomp(s, ""), s);
    vrfyeq_(Pathcomp(s, ".2"), s);
}

// -----------------------------------------------------------------------------

// Replace placeholders, blanks inside included, and keep redirects:
// 1. Check that a placeholder of one word, and one of several words, each become x.
// 2. Check that a redirect stays: a blank right after < or right before >, and a
//    bracketed text whose words a command would hold (an option, a pipe).
void atf_unit::unittest_algo_lib_SubstPlaceholder() {
    vrfyeq_(algo::SubstPlaceholder("a -env:<env> -b"), "a -env:x -b");
    vrfyeq_(algo::SubstPlaceholder("a -part:<partition stream> -fault:offline"), "a -part:x -fault:offline");
    vrfyeq_(algo::SubstPlaceholder("echo x | <command that feeds atf_fault stdin>"), "echo x | x");
    vrfyeq_(algo::SubstPlaceholder("a < in > out"), "a < in > out");
    vrfyeq_(algo::SubstPlaceholder("a <in -n >out"), "a <in -n >out");
    vrfyeq_(algo::SubstPlaceholder("a <in | b >out"), "a <in | b >out");
}

// -----------------------------------------------------------------------------

// Return the stages of command line CMD, joined by "; ".
static tempstr ShellStagesStr(strptr cmd) {
    algo::StringAry stages;
    algo::GetShellStages(cmd, stages);
    tempstr out;
    ind_beg(algo::StringAry_ary_curs, stage, stages) {
        out << (ind_curs(stage).index > 0 ? "; " : "") << stage;
    }ind_end;
    return out;
}

// Check that command line CMD gives the stages EXPECT, joined by "; ".
static void CheckShellStages(strptr cmd, strptr expect) {
    vrfyeq_(ShellStagesStr(cmd), expect);
}

// Split command lines into stages, one table of cases:
// 1. Keywords, nohup, stdbuf, bash -c, a quoted $(, arithmetic, ssh's bash -c.
// 2. Chains, quotes, heredocs, keywords, substitutions, sudo and timeout options, and
//    comments that hold a quote.
// 3. Redirections, xargs, watch, eval, env, sh -lc, subshells, <( ), ${ }, (( )).
// 4. A substitution inside ${ } or an arithmetic expression, a quoted or escaped command
//    word, a cluster of wrapper options whose last takes the next word, env -S, and a
//    function's body.
// 5. Case patterns, array assignments, a $(( that bash reads as $( ( ), a
//    backslash-newline, and a heredoc that let x=1<<2 opens, as bash does.
// 6. A quoted case word, command -v and -V, which run nothing, array-element
//    assignments, and heredoc delimiters that match only exactly, or after tabs under <<-.
// 7. A here-string, whose word ends no line and may hold a substitution, $'...' with an
//    escaped quote, the ( ) | and newline of a [[ ]] test, a ; or newline inside a
//    substitution in a test, which ends only the substitution's command, a test nested in
//    one, a ; that ends a test bash refuses, and the substitutions in the body of a
//    heredoc with a bare delimiter, which a quoted delimiter keeps as text.
// 8. The table of what ends a [[ ]] test, and an esac before a redirection.
void atf_unit::unittest_algo_lib_GetShellStages() {
    CheckShellStages("for f in a b; do amc -bogus; done", "amc -bogus");
    CheckShellStages("if true; then amc -bogus; fi", "true; amc -bogus");
    CheckShellStages("nohup amc -bogus", "amc -bogus");
    CheckShellStages("stdbuf -oL amc -bogus", "amc -bogus");
    CheckShellStages("bash -c 'amc -bogus'", "amc -bogus");
    CheckShellStages("echo '$(' ; amc -bogus", "echo '$('; amc -bogus");
    CheckShellStages("echo $((1+2))", "echo x");
    CheckShellStages("ssh x -- bash -c 'amc 2>&1 | tail'", "ssh x -- bash -c 'amc 2>&1 | tail'; amc; tail");
    CheckShellStages("ssh x -- bash -c 'touch rt-$$; ls -la rt-*'"
                     , "ssh x -- bash -c 'touch rt-$$; ls -la rt-*'; touch rt-$$; ls -la rt-*");

    CheckShellStages("bin/abt amc -build -install", "bin/abt amc -build -install");
    CheckShellStages("git commit -F msg", "git commit -F msg");
    CheckShellStages("X=1 timeout 600 bin/abt amc -build", "bin/abt amc -build");
    CheckShellStages("git add -A && git commit -F msg", "git add -A; git commit -F msg");
    CheckShellStages("echo 'abt; amc' | cat", "echo 'abt; amc'; cat");
    CheckShellStages("cat <<EOF\nabt x\nEOF", "cat");
    CheckShellStages("if bin/abt x; then echo; fi", "bin/abt x; echo");
    CheckShellStages("for f in a; do amc; done", "amc");
    CheckShellStages("x=$(amc -v)", "amc -v");
    CheckShellStages("echo \"`abt -v`\"", "abt -v; echo \"x\"");
    CheckShellStages("sudo -u x amc", "amc");
    CheckShellStages("timeout -s KILL 600 amc", "amc");
    CheckShellStages("acr dmmeta.ns:amc -t", "acr dmmeta.ns:amc -t");
    CheckShellStages("sed -i s/x/y/ cpp/amc/main.cpp", "sed -i s/x/y/ cpp/amc/main.cpp");
    CheckShellStages("git commit -m \"$(cat <<'EOF'\nKeep \"a; amc -v\" quoted\nEOF\n)\"", "cat; git commit -m \"x\"");
    CheckShellStages("cat <<\"END-X\"\nabt x\nEND-X", "cat");
    CheckShellStages("x=$((1<<3))\namc", "amc");
    CheckShellStages("# don't forget\namc -v", "amc -v");
    CheckShellStages("echo hi # it's\nabt -build", "echo hi; abt -build");
    CheckShellStages("echo `echo hi # it's` x; amc", "echo hi; echo x x; amc");
    CheckShellStages("timeout 600 bin/abt amc", "bin/abt amc");

    CheckShellStages("amc -v 2>&1 | tee log", "amc -v; tee log");
    CheckShellStages("amc >out.txt 2> err <in", "amc");
    CheckShellStages("amc &>log &", "amc");
    CheckShellStages("ls | xargs -n 1 amc -v", "ls; amc -v");
    CheckShellStages("watch -n 5 'amc -v'", "amc -v");
    CheckShellStages("eval \"amc -v\"", "amc -v");
    CheckShellStages("env -u B A=1 amc", "amc");
    CheckShellStages("sh -lc \"amc $(pwd)\"", "pwd; amc x");
    CheckShellStages("(cd x && amc) || abt", "cd x; amc; abt");
    CheckShellStages("diff <(amc -v) b", "amc -v; diff x b");
    CheckShellStages("amc -in:${HOME:-a b}/x", "amc -in:$x/x");
    CheckShellStages("((i++)); amc", "amc");
    CheckShellStages("$cmd -v", "$cmd -v");
    CheckShellStages("eval \"$(acr_compl -install)\"", "acr_compl -install; x");
    CheckShellStages("amc \\\n  -v", "amc -v");
    CheckShellStages("acr 'ctype:a|b' -t", "acr 'ctype:a|b' -t");
    CheckShellStages("acr ctype:a # -x isn't", "acr ctype:a");
    CheckShellStages("acr ctype:a#b -x", "acr ctype:a#b -x");
    CheckShellStages("acr ctype:a\\ #b -x", "acr ctype:a\\ #b -x");
    CheckShellStages("a\\ b; c #x", "a b; c");
    CheckShellStages("acr ctype:a > out -x", "acr ctype:a -x");

    CheckShellStages("echo ${X:-$(acr x)}", "acr x; echo $x");
    CheckShellStages("echo $(( $(acr x) + 1 ))", "acr x; echo x");
    CheckShellStages("(( $(acr x) > 1 )) && amc", "acr x; amc");
    CheckShellStages("echo $(( (1+2)*3 )) ${#X} ${X#a}; amc", "echo x $x $x; amc");
    CheckShellStages("echo \"${X:-\"a;b\"}\"; amc", "echo \"$x\"; amc");
    CheckShellStages("\"acr\" x", "acr x");
    CheckShellStages("'acr' x", "acr x");
    CheckShellStages("\\acr x", "acr x");
    CheckShellStages("sudo -iu root acr x", "acr x");
    CheckShellStages("env -iu X acr x", "acr x");
    CheckShellStages("xargs -rI {} acr {}", "acr {}");
    CheckShellStages("timeout --signal=KILL 5 acr x", "acr x");
    CheckShellStages("env -S 'acr x' y", "acr x y");
    CheckShellStages("env --split-string='acr x'", "acr x");
    CheckShellStages("function f { acr x; }", "acr x");
    CheckShellStages("function f() { acr x; }", "acr x");
    CheckShellStages("f() { acr x; }", "f; acr x");

    CheckShellStages("case $x in a) true ;; amc|abt) acr x ;; esac; amc", "true; acr x; amc");
    CheckShellStages("case $x in\n  (a|b) true;;\n  *) acr x\nesac\namc", "true; acr x; amc");
    CheckShellStages("tools=(amc acr); amc", "amc");
    CheckShellStages("tools+=(\"a b\" $(acr x)) amc", "acr x; amc");
    CheckShellStages("echo $((1)+(2)); amc", "1; +; 2; echo x; amc");
    CheckShellStages("a\\\n#b; amc", "a#b; amc");
    CheckShellStages("let x=1<<2\namc\n2\nacr", "let x=1; acr");

    CheckShellStages("case \"a b\" in amc|abt) true;; esac", "true");
    CheckShellStages("case 'in' in amc) true;; esac; acr", "true; acr");
    CheckShellStages("command -v amc; command -pV abt; acr x", "acr x");
    CheckShellStages("command -p amc -v", "amc -v");
    CheckShellStages("a[1]=2 amc; a[$i]+=x acr", "amc; acr");
    CheckShellStages("cat <<EOF\n EOF\nabt x\nEOF\namc", "cat; amc");
    CheckShellStages("cat <<-EOF\nabt x\n\t\tEOF\namc", "cat; amc");
    CheckShellStages("cat <<EOF\nabt x\n\tEOF\nEOF\namc", "cat; amc");

    CheckShellStages("jq . <<< \"$v\"\nbin/amc -v", "jq .; bin/amc -v");
    CheckShellStages("amc <<< \"$(abt)\"", "abt; amc");
    CheckShellStages("read a <<<w; acr x", "read a; acr x");
    CheckShellStages("printf $'it\\'s\\n'; amc -v", "printf $'it\\'s\\n'; amc -v");
    CheckShellStages("[[ $x =~ ^(amc|abt)$ ]] && acr x", "[[ $x =~ ^(amc|abt)$ ]]; acr x");
    CheckShellStages("if ! [[ -n $x || $y ]]; then amc; fi", "[[ -n $x || $y ]]; amc");
    CheckShellStages("[[ \"$(cd x; pwd)\" =~ ^(amc|abt)$ ]] && true", "cd x; pwd; [[ \"x\" =~ ^(amc|abt)$ ]]; true");
    CheckShellStages("[[ `amc x\nabt y` =~ (a|b) ]] && true", "amc x; abt y; [[ x =~ (a|b) ]]; true");
    CheckShellStages("[[ $(cd x; [[ $y =~ (a|b) ]] && amc) =~ (c|d) ]]", "cd x; [[ $y =~ (a|b) ]]; amc; [[ x =~ (c|d) ]]");
    CheckShellStages("[[ -n $x &&\n $y =~ (amc|abt) ]]\nacr x", "[[ -n $x && $y =~ (amc|abt) ]]; acr x");
    CheckShellStages("[[ -n $x ; amc", "[[ -n $x; amc");
    CheckShellStages("cat <<EOF\nsay \"$(acr \"a b\")\" `abt -v`\nEOF\namc", "cat; amc; acr \"a b\"; abt -v");
    CheckShellStages("cat <<'EOF'\n$(acr x)\nEOF\namc", "cat; amc");
    CheckShellStages("cat <<EOF\n$(acr x\nEOF", "cat; acr x");

    // 8. The end of a [[ ]] test: what follows a ]] (a blank, ; & | < > ), a newline, the
    //    end of the text, a backquote, another character), crossed with where the test
    //    stands (top level, in $( ), in ` `, in a substitution inside a test).  A ]] ends
    //    the test when what follows ends a word there; a ` does only where it closes the
    //    substitution, and ]]x is a word of the test.  Each row is the stages bash runs;
    //    a row marked "refused" is a line bash refuses, which reads as its text.
    static const char *ends[][2] = {
        {"[[ -n $y ]] && amc", "[[ -n $y ]]; amc"},
        {"[[ -n $y ]]; amc", "[[ -n $y ]]; amc"},
        {"[[ -n $y ]]&amc", "[[ -n $y ]]; amc"},
        {"[[ -n $y ]]||amc", "[[ -n $y ]]; amc"},
        {"[[ -n $y ]]>/dev/null && amc", "[[ -n $y ]]; amc"},
        {"[[ -n $y ]]</dev/null && amc", "[[ -n $y ]]; amc"},
        {"( [[ -n $y ]]) && amc", "[[ -n $y ]]; amc"},
        {"[[ -n $y ]]\namc", "[[ -n $y ]]; amc"},
        {"[[ -n $y ]]", "[[ -n $y ]]"},
        {"[[ $y == ]]`amc` ]] && acr", "amc; [[ $y == ]]x ]]; acr"},
        {"[[ $y == ]]x ]] && amc", "[[ $y == ]]x ]]; amc"},
        {"[[( -n $y ) ]] && amc", "[[( -n $y ) ]]; amc"},
        {"echo $([[ -n $y ]] && acr) \"amc -v\"", "[[ -n $y ]]; acr; echo x \"amc -v\""},
        {"echo $([[ -n $y ]]; acr) \"amc -v\"", "[[ -n $y ]]; acr; echo x \"amc -v\""},
        {"echo $([[ -n $y ]]&acr) \"amc -v\"", "[[ -n $y ]]; acr; echo x \"amc -v\""},
        {"echo $([[ -n $y ]]||acr) \"amc -v\"", "[[ -n $y ]]; acr; echo x \"amc -v\""},
        {"echo $([[ -n $y ]]>/dev/null) \"amc -v\"", "[[ -n $y ]]; echo x \"amc -v\""},
        {"echo $([[ -n $y ]]) \"amc -v\"", "[[ -n $y ]]; echo x \"amc -v\""},
        {"echo $([[ -n $y ]]\nacr) \"amc -v\"", "[[ -n $y ]]; acr; echo x \"amc -v\""},
        {"echo $([[ -n $y ]]", "[[ -n $y ]]; echo"},// refused
        {"echo $([[ $y == ]]`acr` ]]) \"amc -v\"", "acr; [[ $y == ]]x ]]; echo x \"amc -v\""},
        {"echo $([[ $y == ]]x ]]) \"amc -v\"", "[[ $y == ]]x ]]; echo x \"amc -v\""},
        {"echo `[[ -n $y ]] && acr` \"amc -v\"", "[[ -n $y ]]; acr; echo x \"amc -v\""},
        {"echo `[[ -n $y ]]; acr` \"amc -v\"", "[[ -n $y ]]; acr; echo x \"amc -v\""},
        {"echo `[[ -n $y ]]&acr` \"amc -v\"", "[[ -n $y ]]; acr; echo x \"amc -v\""},
        {"echo `[[ -n $y ]]||acr` \"amc -v\"", "[[ -n $y ]]; acr; echo x \"amc -v\""},
        {"echo `[[ -n $y ]]>/dev/null` \"amc -v\"", "[[ -n $y ]]; echo x \"amc -v\""},
        {"echo `( [[ -n $y ]])` \"amc -v\"", "[[ -n $y ]]; echo x \"amc -v\""},
        {"echo `[[ -n $y ]]\nacr` \"amc -v\"", "[[ -n $y ]]; acr; echo x \"amc -v\""},
        {"echo `[[ -n $y ]]", "[[ -n $y ]]; echo"},// refused
        {"echo `[[ -n $y ]]` \"amc -v\"", "[[ -n $y ]]; echo x \"amc -v\""},
        {"echo `[[ $y == ]]x ]]` \"amc -v\"", "[[ $y == ]]x ]]; echo x \"amc -v\""},
        {"[[ $([[ -n $y ]] && acr) == \"amc -v\" ]]", "[[ -n $y ]]; acr; [[ x == \"amc -v\" ]]"},
        {"[[ $([[ -n $y ]]; acr) == \"amc -v\" ]]", "[[ -n $y ]]; acr; [[ x == \"amc -v\" ]]"},
        {"[[ $([[ -n $y ]]&acr) == \"amc -v\" ]]", "[[ -n $y ]]; acr; [[ x == \"amc -v\" ]]"},
        {"[[ $([[ -n $y ]]||acr) == \"amc -v\" ]]", "[[ -n $y ]]; acr; [[ x == \"amc -v\" ]]"},
        {"[[ $([[ -n $y ]]>/dev/null) == \"amc -v\" ]]", "[[ -n $y ]]; [[ x == \"amc -v\" ]]"},
        {"[[ $([[ -n $y ]]) == \"amc -v\" ]]", "[[ -n $y ]]; [[ x == \"amc -v\" ]]"},
        {"[[ $([[ -n $y ]]\nacr) == \"amc -v\" ]]", "[[ -n $y ]]; acr; [[ x == \"amc -v\" ]]"},
        {"[[ $([[ -n $y ]]", "[[ -n $y ]]; [["},// refused
        {"[[ $([[ $y == ]]`acr` ]]) == \"amc -v\" ]]", "acr; [[ $y == ]]x ]]; [[ x == \"amc -v\" ]]"},
        {"[[ $([[ $y == ]]x ]]) == \"amc -v\" ]]", "[[ $y == ]]x ]]; [[ x == \"amc -v\" ]]"},
        {"[[ `[[ -n $y ]]` == \"amc -v\" ]]", "[[ -n $y ]]; [[ x == \"amc -v\" ]]"},
        {"[[ `[[ -n $y ]] && acr` == \"amc -v\" ]]", "[[ -n $y ]]; acr; [[ x == \"amc -v\" ]]"},
        {"[[ `[[ -n $y ]];acr` == \"amc -v\" ]]", "[[ -n $y ]]; acr; [[ x == \"amc -v\" ]]"},
        {"case x in a) amc;; esac>/dev/null; acr", "amc; acr"},
    };
    // every row runs, and the failure names each row that gives other stages
    tempstr wrong;
    for (int i = 0; i < int(sizeof(ends) / sizeof(ends[0])); i++) {
        tempstr out(ShellStagesStr(ends[i][0]));
        if (out != ends[i][1]) {
            wrong << "\n  row " << i << ": " << algo::strptr_ToSsim(ends[i][0]) << " gives " << out;
        }
    }
    vrfyeq_(wrong, "");
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_SubstringIndex() {
    vrfy_(algo::SubstringIndex("",'.',3) == "");
    vrfy_(algo::SubstringIndex("a.",'.',1) == "a");
    vrfy_(algo::SubstringIndex("a.b",'.',1) == "a");
    vrfy_(algo::SubstringIndex("a.b.c",'.',-1) == "c");
    vrfy_(algo::SubstringIndex("a.b.c",'.',-2) == "b.c");
    vrfy_(algo::SubstringIndex("a.b.c",'.',-3) == "a.b.c");
    vrfy_(algo::SubstringIndex("a.b.c",'.',1) == "a");
    vrfy_(algo::SubstringIndex("a.b.c",'.',2) == "a.b");
    vrfy_(algo::SubstringIndex("a.b.c",'.',3) == "a.b.c");
}

// -----------------------------------------------------------------------------

static void CheckAligned(const char *in_a, const char *in_b, int result) {
    cstring a;
    cstring b;
    a=in_a;
    b=in_b;
    vrfy_(AlignedEqual(a,b)==(result!=0));
}

void atf_unit::unittest_algo_lib_Aligned() {
    CheckAligned("abcd", "abcd", 1);
    CheckAligned("abcd", "abce", 0);
    CheckAligned("0123456789ABCDEFkyky", "0123456789ABCDEFkyky", 1);
    CheckAligned("0123456789ABCDEFkyky", "0123456789ABCDEFkyk", 0);
    CheckAligned("0123456789ABCDEFkyky", "0123456789ABCDEFkyyk", 0);
    CheckAligned("", "", 1);
}

// -----------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_CString() {
    {
        cstring a("test");
        vrfy_(ch_N(a) == 4);

        const char *t = "test";
        vrfy_(strptr(a) == t);
        vrfy_(!(strptr(a)!=strptr(t)));

        strptr b("t");
        vrfy_(b<strptr(a));
        vrfy_(!(strptr(a)==strptr(b)));

        cstring c("u");
        vrfy_(!(strptr(a)==strptr(c)));

        a = "T";
        a<<'c';
        a<<'t';
        a<<'i';
        vrfy_(a == "Tcti");
    }
    // Test printing i64
    {
        cstring s;
        s<<i64(2345234523452345234LL);
        vrfy_(s == "2345234523452345234");
    }
    {
        cstring a("abcdefghijklmnopqrstuvwxyz");
        vrfy_(a == a);
        vrfy_(a == "abcdefghijklmnopqrstuvwxyz");
        vrfy_("a" < a);
    }
    // Test printing ints and float
    {
        cstring b;
        b="";
        int i = 14;
        b<<i;
        vrfy_(b=="14");

        float f=1.3f;
        ch_RemoveAll(b);
        b<<f;
        vrfy_(b=="1.3");
    }

    {
        cstring b("bbbbb");
        tempstr x;
        x<<b;
        cstring a(x);
        vrfy_(a=="bbbbb");
    }

    {
        strptr x("xxx");
        cstring X(x);
        X<<"yyy";
        vrfy_(cstring(x)=="xxx");
        vrfy_(X=="xxxyyy");
    }
    // Check temporary strings.
    {
        tempstr a;
        a<<strptr("bbbb");
        tempstr b;
        b<<((char*)"xxxxx");
    }
    {
        cstring test("abcdefgh");
        cstring test2;
        test2 = ch_FirstN(test,5);
        vrfy_(test2=="abcde");
        test=test2;
        test2 = ch_LastN(test,2);
        vrfy_(test2=="de");
    }
    {
        cstring test("abcdefgh");
        cstring test2;
        test2 = ch_FirstN(test,5);
        vrfy_(test2=="abcde");
    }
    {
        cstring result("test TEST TeSt");
        Replace(result, "test", "check", false, true);
        vrfy_(result==strptr("check CHECK ChEck"));
    }

    {
        cstring S("This is a string");
        S.ch_n = 4;
        vrfy_(S=="This");
    }


    {// Check trimming.
        vrfy_(algo::TrimmedRight("  test test ") == "  test test");
        vrfy_(algo::TrimmedLeft ("  test test ") == "test test ");
        vrfy_(algo::Trimmed     ("  test test ") == "test test");
        vrfy_(algo::LimitLengthEllipsis("123456789",9) == "123456789");
        vrfy_(algo::LimitLengthEllipsis("123456789",8) == "12345...");
        vrfy_(algo::LimitLengthEllipsis("123456789",1) == ".");
        vrfy_(algo::LimitLengthEllipsis("123456789",4) == "1...");
    }

    {
        cstring s;
        ch_Addary(s, strptr((char*)"abc",3));
        vrfy_(s=="abc");
    }
}

// --------------------------------------------------------------------------------

static tempstr Reversed(strptr s) {
    tempstr ret;
    ch_Reserve(ret,s.n_elems);
    for (int i=0; i<s.n_elems; i++) {
        ret.ch_elems[s.n_elems-1-i]=s.elems[i];
    }
    ret.ch_n = s.n_elems;
    return ret;
}

// --------------------------------------------------------------------------------

static void CheckFindFirst(strptr str, char c, algo::i32_Range expect) {
    int offset = expect.beg==expect.end ? -1 : expect.beg;

    vrfy_(algo::ch_FindFirst(str,c) == expect);
    vrfy_(algo::ch_FindLast(Reversed(str),c) == algo::i32_Range(str.n_elems-expect.end,str.n_elems-expect.beg));
    vrfy_(algo::FindStr(str,tempstr()<<c) == offset);
    vrfy_(algo::FindFrom(str,tempstr()<<c,0) == offset);
    vrfy_(algo::FindFrom(str,c,0) == offset);
    vrfy_(algo::FindChar(str,c) == offset);
    if (expect.beg == str.n_elems -1 && expect.end == str.n_elems) {
        vrfy_(algo::EndsWithQ(str,tempstr()<<c));
    }
    if (expect.beg == 0 && expect.end == 1) {
        vrfy_(algo::StartsWithQ(str,tempstr()<<c));
    }
    {
        algo::StringIter iter(str);
        vrfy_(GetTokenStrptr(iter,tempstr()<<c)==FirstN(str,expect.beg));
    }
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_StringFind() {
    CheckFindFirst("a",'a', algo::i32_Range(0,1));
    CheckFindFirst("a",'b', algo::i32_Range(1,1));
    CheckFindFirst("",'b', algo::i32_Range(0,0));
    CheckFindFirst("aa",'a', algo::i32_Range(0,1));
    CheckFindFirst("aaa",'a', algo::i32_Range(0,1));
    CheckFindFirst("bbba",'a', algo::i32_Range(3,4));
}

// -----------------------------------------------------------------------------

// Replace every whole-identifier occurrence of IDENT in TEXT with TO, and return the
// replacement count followed by the resulting text, so one comparison pins both.
static tempstr ReplaceIdentIn(strptr text, strptr ident, strptr to) {
    tempstr ret;
    tempstr out(text);
    int nrep = ReplaceIdent(out,ident,to);
    ret << nrep << " " << out;
    return ret;
}

void atf_unit::unittest_algo_lib_ReplaceIdent() {
    vrfyeq_(ReplaceIdentIn("*this","*this","parent"),"1 parent");
    // the head of a longer identifier is not the identifier, and a rejected occurrence
    // is not counted
    vrfyeq_(ReplaceIdentIn("*thisvalue","*this","parent"),"0 *thisvalue");
    vrfyeq_(ReplaceIdentIn("u32(*thisvalue + ssizeof(*this))","*this","parent")
            ,"1 u32(*thisvalue + ssizeof(parent))");
    // an occurrence hidden inside a rejected one still matches
    vrfyeq_(ReplaceIdentIn("xa-a-a","a-a","Z"),"1 xa-Z");
    // the scan resumes after an accepted occurrence too, not only after a rejected one
    vrfyeq_(ReplaceIdentIn("f(*this,*this)","*this","parent"),"2 f(parent,parent)");
    vrfyeq_(ReplaceIdentIn("","*this","parent"),"0 ");
    vrfyeq_(ReplaceIdentIn("*this","","parent"),"0 *this");
    // the same characters inside a string literal, a character literal or a comment are
    // content and name nothing, so they are copied through
    vrfyeq_(ReplaceIdentIn("u32(sizeof(\"parent\"))","parent","rec")
            ,"0 u32(sizeof(\"parent\"))");
    vrfyeq_(ReplaceIdentIn("u32(1 /* parent */)","parent","rec"),"0 u32(1 /* parent */)");
    vrfyeq_(ReplaceIdentIn("n = 1; // parent\n","parent","rec"),"0 n = 1; // parent\n");
    // code on either side of a span is still substituted, so a span ends where its own
    // terminator says
    vrfyeq_(ReplaceIdentIn("f(parent,\"parent\",parent)","parent","rec")
            ,"2 f(rec,\"parent\",rec)");
    vrfyeq_(ReplaceIdentIn("f(/* parent */ parent)","parent","rec"),"1 f(/* parent */ rec)");
    // an escaped quote does not end the literal it sits in, and a quote character
    // carried as a char literal does not open one
    vrfyeq_(ReplaceIdentIn("f(\"a\\\"parent\",parent)","parent","rec")
            ,"1 f(\"a\\\"parent\",rec)");
    vrfyeq_(ReplaceIdentIn("f('\"',parent)","parent","rec"),"1 f('\"',rec)");
    // A raw string literal's payload quote does not end it; only its opening delimiter
    // closes it, so a payload that spells )" stays payload.
    vrfyeq_(ReplaceIdentIn("f(R\"(a \"parent\" b)\",parent)","parent","rec")
            ,"1 f(R\"(a \"parent\" b)\",rec)");
    vrfyeq_(ReplaceIdentIn("f(R\"x(a )\" parent)x\",parent)","parent","rec")
            ,"1 f(R\"x(a )\" parent)x\",rec)");
    vrfyeq_(ReplaceIdentIn("f(u8R\"(parent)\",parent)","parent","rec")
            ,"1 f(u8R\"(parent)\",rec)");
    // an R that ends a longer name heads no raw string: the literal beside it is an
    // ordinary one and ends at its own closing quote
    vrfyeq_(ReplaceIdentIn("f(gR\"parent\",parent)","parent","rec"),"1 f(gR\"parent\",rec)");
    // an unterminated span runs to the end of the text
    vrfyeq_(ReplaceIdentIn("f(\"parent","parent","rec"),"0 f(\"parent");
    vrfyeq_(ReplaceIdentIn("f(R\"(parent,parent)","parent","rec"),"0 f(R\"(parent,parent)");
    vrfyeq_(ReplaceIdentIn("f(R\"a(parent)b\",parent)","parent","rec")
            ,"0 f(R\"a(parent)b\",parent)");
}

// -----------------------------------------------------------------------------

static tempstr ToLower(strptr s) {
    tempstr ret(s);
    MakeLower(ret);
    return ret;
}

static tempstr ToUpper(strptr s) {
    tempstr ret(s);
    MakeUpper(ret);
    return ret;
}

void atf_unit::unittest_algo_lib_StringCase() {
    vrfyeq_(ToLower("A"),"a");
    vrfyeq_(ToLower("a"),"a");
    vrfyeq_(ToLower("AAA"),"aaa");

    vrfyeq_(ToUpper("A"),"A");
    vrfyeq_(ToUpper("a"),"A");
    vrfyeq_(ToUpper("aaa"),"AAA");
}

// --------------------------------------------------------------------------------

void atf_unit::unittest_algo_lib_Tabulate() {
    strptr text = ""
        "abcd\ta\tee\t\n"
        "aa\tbbbbbb\tasdfasdfasdfa\n";
    tempstr result(Tabulated(text, "\t", "lrc", 3));
    vrfyeq_(result,""
            "abcd        a        ee\n"
            "aa     bbbbbb   asdfasdfasdfa\n");
    prlog(result);
}

// --------------------------------------------------------------------------------

static tempstr TestSepCurs(strptr line, char sep) {
    tempstr ret;
    ind_beg(algo::Sep_curs,token,line,sep) {
        ret << Keyval(tempstr()<<ind_curs(token).index,token);
    }ind_end;
    return ret;
}

void atf_unit::unittest_algo_lib_StringSepCurs() {
    vrfyeq_(TestSepCurs(""         ,'\0'),strptr("0:\"\""));
    vrfyeq_(TestSepCurs("abc"      ,'\0'),strptr("0:abc"));
    vrfyeq_(TestSepCurs("abc"      ,'|') ,strptr("0:abc"));
    vrfyeq_(TestSepCurs("a|b|c"    ,'|') ,strptr("0:a  1:b  2:c"));
    vrfyeq_(TestSepCurs("a||b||c|" ,'|') ,strptr("0:a  1:\"\"  2:b  3:\"\"  4:c  5:\"\""));
    vrfyeq_(TestSepCurs("abc|bce,cde def\tefgh",'|'),strptr("0:abc  1:\"bce,cde def\\tefgh\""));
}

void atf_unit::unittest_algo_lib_LongStr() {
    u64 gb = u64(1) << 30;
    {
        u64 size = 5 * gb;
        cstring str;
        algo::ch_Reserve(str, size); // 8GB block allocated
        vrfyeq_(str.ch_max, size);
    }
    {
        u64 size = gb;
        cstring str;
        algo::ch_Reserve(str, size); // 8GB block reused
        vrfyeq_(str.ch_max, size);
    }
}
