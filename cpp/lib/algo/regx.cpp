// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2012 AlgoEngineering LLC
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
// Target: algo_lib (lib) -- Support library for all executables
// Exceptions: NO
// Source: cpp/lib/algo/regx.cpp -- Sql Regx implementation
//
// Regx parser and matcher.  It matches on all paths at once (a Pike VM,
// https://swtch.com/~rsc/regexp/regexp2.html), so backtracking blowups never occur.
// It supports char ranges, wildcards, anchors and capture groups, and exits at the
// first accept: "a.*" against an infinite string stops once 'a' matches, and a search
// reports the earliest end, and of the paths ending there the one that began first.
// Compiling costs time and memory linear in the pattern: each state keeps a few arcs,
// in priority order, states that consume nothing included, and the matcher walks
// those at each character (ScanString).
// Main types:
// Regx          - compiled expression
// RegxStyle     - syntax style: default, shell, sql, acr, literal
// RegxState     - NFA state with its operation, char ranges and output states
// RegxOp        - instruction the NFA executes
// During parsing:
// RegxExpr      - an expression as one input state (in) and a set of output states (out)
// RegxParse     - the expression stack and other temporaries

#include "include/algo.h"
#include <algorithm>

static int RegxState_ReadStrptrChClass(algo_lib::RegxState &state, strptr str, int i); // ignore:static_fwd_decl
static int SingleOutput(algo::U32Ary &arc); // ignore:static_fwd_decl

// -----------------------------------------------------------------------------

static inline u16 ChRange(u16 beg, u16 end) {
    return (beg<<8) | (end-1);
}
static inline u16 ChRangeBeg(u16 ch_range) {
    return (ch_range>>8)&0xff;
}
static inline u16 ChRangeEnd(u16 ch_range) {
    return (ch_range & 0xff)+1;
}
static inline bool ChRangeContains(u16 ch_range, u16 ch) {
    return ch >= ChRangeBeg(ch_range) && ch < ChRangeEnd(ch_range);
}

// Add an arc to state TO to the arcs ARC, unless ARC holds it.  A state has a few
// arcs, so the scan is short.
static void ArcAdd(algo::U32Ary &arc, u32 to) {
    bool found = false;
    ind_beg(algo::U32Ary_ary_curs,id,arc) {
        found = found || id == to;
    }ind_end;
    if (!found) {
        ary_Alloc(arc) = to;
    }
}
static void TraceParse(algo_lib::RegxParse &regxparse, int i, int phase) {
    if (phase==0) { //parse
        prlog("parse: "
              <<Keyval("expr",regxparse.input)
              <<Keyval("index",i)
              <<Keyval("ch",regxparse.input[i])
              <<Keyval("n",ary_expr_N(regxparse))
              <<Keyval("lastexpr",ToDbgString(ary_expr_Last(regxparse))));
    } else if (phase==1) {//finalize
        prlog("parse: finalize: ");
        prlog(ToDbgString(regxparse));
    }
}

// -----------------------------------------------------------------------------

static algo_lib::RegxState &NewState(algo_lib::Regx &regx, algo_lib::RegxOp op) {
    algo_lib::RegxState &ret = state_Alloc(regx);
    ret.op = op;
    return ret;
}

// Create a regx state, push an expression describing it on the expression stack, and
// return the state.
static algo_lib::RegxState& NewExprState(algo_lib::RegxParse &regxparse, algo_lib::RegxOp op = algo_lib::RegxOp()) {
    algo_lib::RegxExpr  &expr = ary_expr_Alloc(regxparse);
    type_SetEnum(expr.type, algo_lib_RegxToken_type_expr);
    int state_idx = state_N(*regxparse.p_regx);
    expr.first = state_idx;
    ary_Alloc(expr.last) = u32(state_idx);
    algo_lib::RegxState &state=state_Alloc(*regxparse.p_regx);
    state.op=op;
    return state;
}

// -----------------------------------------------------------------------------

static inline bool AcceptAllQ(const algo_lib::RegxOp &op) {
    return op.op == algo_lib_RegxOp_accept && op.imm==1;
}
// True when STATE has an arc to an accept state.
static bool NextAcceptQ(algo_lib::Regx &regx, algo_lib::RegxState &state) {
    bool ret = false;
    ind_beg(algo::U32Ary_ary_curs,id,state.next) {
        ret = ret || state_qFind(regx,id).op.op == algo_lib_RegxOp_accept;
    }ind_end;
    return ret;
}

// True when OP only forwards the match: it consumes nothing and always succeeds.
static bool BranchQ(const algo_lib::RegxOp &op) {
    return op.op == algo_lib_RegxOp_true && op.consume == 0;
}

// True when OP consumes one character, whichever character it is: a dot.
static bool AnyCharQ(const algo_lib::RegxOp &op) {
    return op.op == algo_lib_RegxOp_true && op.consume == 1;
}

// True when state ID of REGX reaches accept directly and loops through a dot back to
// itself, as the branch state of ".*" does.
static bool DotLoopQ(algo_lib::Regx &regx, u32 id) {
    algo_lib::RegxState &state = state_qFind(regx, id);
    bool loop = false;
    ind_beg(algo::U32Ary_ary_curs,next,state.next) {
        algo_lib::RegxState &other = state_qFind(regx, next);
        if (AnyCharQ(other.op)) {
            ind_beg(algo::U32Ary_ary_curs,back,other.next) {
                loop = loop || back == id;
            }ind_end;
        }
    }ind_end;
    return loop && NextAcceptQ(regx, state);
}

// True when state ID of REGX accepts every suffix by itself, or has an arc to a state
// that does.
static bool AcceptAllSeedQ(algo_lib::Regx &regx, u32 id) {
    bool ret = DotLoopQ(regx, id);
    ind_beg(algo::U32Ary_ary_curs,next,state_qFind(regx, id).next) {
        ret = ret || AcceptAllQ(state_qFind(regx, next).op);
    }ind_end;
    return ret;
}

// Mark every state of REGX from which every remaining suffix of the subject matches,
// so a matcher reaching one can stop, and set accepts_all when the start state is one.
// Only a state that consumes nothing can accept every suffix, because end of input is
// not a character: promoting the dot of "a..*" would let it match "a".  A branch state
// accepts every suffix when a successor does, or when it reaches accept directly and
// loops through a dot back to itself, as in ".*".
// The marks spread backward from the seeds over the arcs into branch states, each arc
// examined once, so 2000 ".*" in a row cost 2000 steps, never a pass per state.
static void CalcAcceptsAllQ(algo_lib::Regx &regx) {
    i32 nstate = i32(state_N(regx));
    algo::U32Ary start; // START[v]..START[v+1]: where PRED lists the branch states reaching v
    algo::U32Ary fill;  // next free slot of each state's run in PRED
    algo::U32Ary pred;  // branch states, grouped by the state their arc reaches
    algo::U32Ary todo;  // marked states whose predecessors are not yet examined
    ary_AllocNVal(start, nstate + 1, 0);
    ind_beg(algo_lib::regx_state_curs,state,regx) if (BranchQ(state.op)) {
        ind_beg(algo::U32Ary_ary_curs,to,state.next) {
            ary_qFind(start, to + 1)++;
        }ind_end;
    }ind_end;
    for (i32 v = 1; v <= nstate; v++) {
        ary_qFind(start, v) += ary_qFind(start, v - 1);
    }
    ary_Setary(fill, start);
    ary_AllocNVal(pred, ary_qFind(start, nstate), 0);
    ind_beg(algo_lib::regx_state_curs,state,regx) if (BranchQ(state.op)) {
        ind_beg(algo::U32Ary_ary_curs,to,state.next) {
            ary_qFind(pred, ary_qFind(fill, to)++) = u32(ind_curs(state).index);
        }ind_end;
    }ind_end;
    ind_beg(algo_lib::regx_state_curs,state,regx) {
        if (BranchQ(state.op) && AcceptAllSeedQ(regx, u32(ind_curs(state).index))) {
            ary_Alloc(todo) = u32(ind_curs(state).index);
        }
    }ind_end;
    ind_beg(algo::U32Ary_ary_curs,id,todo) {
        state_qFind(regx, id).op = algo_lib::RegxOp(algo_lib_RegxOp_accept,1,1);
    }ind_end;
    while (ary_N(todo) > 0) {
        u32 v = ary_qLast(todo);
        ary_RemoveLast(todo);
        for (u32 k = ary_qFind(start, v); k < ary_qFind(start, v + 1); k++) {
            u32 u = ary_qFind(pred, k);
            algo_lib::RegxState &other = state_qFind(regx, u);
            if (BranchQ(other.op)) {
                other.op = algo_lib::RegxOp(algo_lib_RegxOp_accept,1,1);
                ary_Alloc(todo) = u;
            }
        }
    }
    accepts_all_Set(regx.flags, nstate > 0 && AcceptAllQ(state_qFind(regx,0).op));
}

// -----------------------------------------------------------------------------

// Replace the ranges of CH_CLASS with their complement over 0..255.  The ranges may
// arrive unordered and overlapping, as in [^\da-f0], so the complement is built from
// a sorted copy.
static void Negate(algo::U16Ary &ch_class) {
    algo::U16Ary sorted;
    ary_Setary(sorted, ary_Getary(ch_class));
    std::sort(sorted.ary_elems, sorted.ary_elems + sorted.ary_n);
    ary_RemoveAll(ch_class);
    int L = 0;
    ind_beg(algo::U16Ary_ary_curs, R, sorted) {
        if (L < ChRangeBeg(R)) {
            ary_Alloc(ch_class) = ChRange(L,ChRangeBeg(R));
        }
        L = i32_Max(L, ChRangeEnd(R));
    }ind_end;
    if (L < 256) {
        ary_Alloc(ch_class) = ChRange(L,256);
    }
}

// -----------------------------------------------------------------------------

static void OptimizeChClass(algo_lib::RegxState &state) {
    // sort the ranges, remove overlaps, coalesce touching ranges
    if (state.op.op == algo_lib_RegxOp_charrange) {
        std::sort(state.ch_class.ary_elems, state.ch_class.ary_elems + state.ch_class.ary_n);
        //ary_QuickSort(ch_class);
        int prev = -1;
        int end = 0;
        frep_(idx,ary_N(state.ch_class)) {
            u16 R = ary_qFind(state.ch_class, idx);
            u16 Rbeg = ChRangeBeg(R);
            u16 Rend = ChRangeEnd(R);
            Rbeg = i32_Max(Rbeg, end);    // remove overlap
            int new_end = i32_Max(end, Rend);
            if (prev>=0 && Rbeg == end) { // coalesce
                u16 &Rprev=ary_qFind(state.ch_class, prev);
                Rprev=ChRange(ChRangeBeg(Rprev), new_end);
                Rend = 0;
            }
            end = new_end;
            if (Rend > Rbeg) {
                prev++;
                ary_qFind(state.ch_class, prev) = ChRange(Rbeg,Rend);
            }
        }
        state.ch_class.ary_n = prev + 1;
        // rewrite a single-character range as a simpler test and a full range as true
        if (ary_N(state.ch_class)==1) {
            u16 R=ary_qFind(state.ch_class,0);
            u16 Rbeg =ChRangeBeg(R);
            u16 Rend =ChRangeEnd(R);
            if (Rend==Rbeg+1) {
                ary_RemoveAll(state.ch_class);
                state.op.op=algo_lib_RegxOp_char;
                state.op.imm=Rbeg;
            } else if (Rbeg==0 && Rend==256) {
                ary_RemoveAll(state.ch_class);
                state.op.op=algo_lib_RegxOp_true;
                state.op.imm=0;
            }
        }
    }
}

// -----------------------------------------------------------------------------

// Add character range BEG..END (inclusive) to CH_CLASS.
static void AddCharRange(algo::U16Ary &ch_class, int beg, int end=0) {
    // this range is EXCLUSIVE
    if (end==0) {
        end=beg;
    }
    ary_Alloc(ch_class) = ChRange(beg,end+1);
}

// Add to STATE the characters the escape \C stands for, and return true.  An escape
// that amcdb.regxmacro declares stands for its class (\d for a digit); any other
// stands for C itself.
static bool RegxState_ReadMacro(algo_lib::RegxState &state, char c) {
    algo::U16Ary temp;
    bool neg = false;
    algo::strptr pair = algo_lib::RegxMacroClass(c, neg);
    if (elems_N(pair) == 0) {
        AddCharRange(temp, u8(c));
    }
    for (int i = 0; i + 1 < elems_N(pair); i += 2) {
        AddCharRange(temp, u8(pair[i]), u8(pair[i+1]));
    }
    if (neg) {
        Negate(temp);
    }
    ary_Addary(state.ch_class, ary_Getary(temp));
    return true;
}

// -----------------------------------------------------------------------------

// Read the class in STR from index I, after its '[', into STATE, and return the index
// of the closing ']'.  The class has the canonical form RegxNormalize writes: an
// optional '^', then members, each a character or a backslash and a character,
// optionally starting a range '-' to another.  An escape that amcdb.regxmacro
// declares is a member of its own.  The class is always closed.
static int RegxState_ReadStrptrChClass(algo_lib::RegxState &state, strptr str, int i) {
    bool neg = false;
    int n = elems_N(str);
    if (i < n && str[i] == '^') {
        neg = true;
        i++;
    }
    algo::U16Ary &ch_class = state.ch_class;
    while (i < n && str[i] != ']') {
        if (str[i] == '\\' && i + 1 < n && algo_lib::RegxMacroQ(str[i+1])) {
            RegxState_ReadMacro(state, str[i+1]);
            i += 2;
        } else {
            bool esc = str[i] == '\\' && i + 1 < n;
            int lo = u8(str[esc ? i + 1 : i]);
            i += esc ? 2 : 1;
            int hi = lo;
            if (i + 1 < n && str[i] == '-' && str[i+1] != ']') {
                bool hiesc = str[i+1] == '\\' && i + 2 < n;
                hi = u8(str[hiesc ? i + 2 : i + 1]);
                i += hiesc ? 3 : 2;
            }
            AddCharRange(ch_class, lo, i32_Max(hi, lo));
        }
    }
    if (neg) {
        Negate(ch_class);
    }
    return i;
}

// -----------------------------------------------------------------------------

// Add TO as a next for all of E's next states.
static void Connect(algo_lib::Regx &regx, algo_lib::RegxExpr &E, int to) {
    ind_beg(algo::U32Ary_ary_curs,id,E.last) {
        ArcAdd(state_qFind(regx, id).next, u32(to));
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return the top expression of the stack when its precedence is <= TYPE; else NULL.
static algo_lib::RegxExpr *RegxExpr_Last(algo_lib::RegxParse &regxparse, algo_lib::RegxToken type) {
    algo_lib::RegxExpr *retval = NULL;
    if (ary_expr_N(regxparse) > 0) {
        algo_lib::RegxExpr &last = ary_expr_qLast(regxparse);
        if (last.type.type <= type.type) {
            retval = &last;
        }
    }
    return retval;
}

// -----------------------------------------------------------------------------

// stack  precedence    action
// A B    >=EXPR        concat
// A|B    >=OR          alternate
static void Reduce(algo_lib::RegxParse &regxparse, int prec) {
    algo_lib::Regx &regx = *regxparse.p_regx;
    int n;
    bool reduce;
    do {
        n = ary_expr_N(regxparse);
        if (n<2) {
            break;
        }
        ary_expr_Reserve(regxparse,1);// prevent crash later
        algo_lib::RegxExpr &A = ary_expr_qFind(regxparse, n-2);
        algo_lib::RegxExpr &B = ary_expr_qFind(regxparse, n-1);
        reduce = false;
        if ((prec >= algo_lib_RegxToken_type_start && A.type == algo_lib_RegxToken_type_start && B.type == algo_lib_RegxToken_type_expr)
            || (prec >= algo_lib_RegxToken_type_expr && A.type == algo_lib_RegxToken_type_expr && B.type == algo_lib_RegxToken_type_expr)) {
            Connect(regx, A, B.first);// connect A->B
            algo::TSwap(A.last,B.last);// B's outputs are new expression's outputs
            ary_expr_RemoveLast(regxparse);// delete B
            reduce=true;
        } else if (prec >= algo_lib_RegxToken_type_or && A.type == algo_lib_RegxToken_type_or && B.type == algo_lib_RegxToken_type_expr) {
            // A is the expression left of |, B the one right of it; the new state branches into both
            algo_lib::RegxState &state=NewState(regx,algo_lib::RegxOp(algo_lib_RegxOp_true,0,0));
            // branch
            ary_Alloc(state.next) = u32(A.first);
            ary_Alloc(state.next) = u32(B.first);
            A.first=state_N(regx)-1;
            A.type = algo_lib_RegxToken_type_expr;
            ary_Addary(A.last,ary_Getary(B.last));
            ary_expr_Remove(regxparse,n-1);// delete B
            reduce=true;
        }
    } while (reduce);
}

// -----------------------------------------------------------------------------

static bool ZeroOrMore(algo_lib::RegxParse &regxparse) {
    algo_lib::Regx &regx = *regxparse.p_regx;
    bool processed = false;
    if (algo_lib::RegxExpr  *regx_expr = RegxExpr_Last(regxparse, algo_lib_RegxToken_type_expr)) {
        int    n = state_N(regx);
        algo_lib::RegxState &state = NewState(regx,algo_lib::RegxOp(algo_lib_RegxOp_true,0,0));
        ary_Alloc(state.next) = u32(regx_expr->first);// leads to expression
        Connect(regx, *regx_expr, n);// expr goes back here

        ary_Alloc(regx_expr->last) = u32(n);
        regx_expr->first = n;
        processed = true;
    }
    return processed;
}

static bool OneOrMore(algo_lib::RegxParse &regxparse) {
    bool processed=false;
    algo_lib::Regx &regx = *regxparse.p_regx;
    if (algo_lib::RegxExpr *regx_expr = RegxExpr_Last(regxparse, algo_lib_RegxToken_type_expr)) {
        Connect(regx, *regx_expr, regx_expr->first);// jump to beginning
        processed = true;
    }
    return processed;
}

// -----------------------------------------------------------------------------

// Push left paren to the parsing stack
static bool LeftParen(algo_lib::RegxParse &regxparse) {
    NewExprState(regxparse,algo_lib::RegxOp(algo_lib_RegxOp_lparen,0,regxparse.nextgroup++));
    ary_expr_qLast(regxparse).type = algo_lib_RegxToken_type_lparen;
    return true;
}

// -----------------------------------------------------------------------------

static bool RightParen(algo_lib::RegxParse &regxparse) {
    algo_lib::Regx &regx=*regxparse.p_regx;
    bool processed=false;
    algo_lib::RegxExpr *A = ary_expr_Find(regxparse, ary_expr_N(regxparse)-2);
    algo_lib::RegxExpr *B = ary_expr_Find(regxparse, ary_expr_N(regxparse)-1);
    if (B && B->type == algo_lib_RegxToken_type_lparen) {
        // empty parentheses
        int n=state_N(regx);
        algo_lib::RegxState &state=NewState(regx,algo_lib::RegxOp(algo_lib_RegxOp_rparen,0,0));
        state.op.imm=state_qFind(regx,B->first).op.imm;// the group B's lparen opens
        Connect(regx, *B, n);
        B->type = algo_lib_RegxToken_type_expr;
        ary_RemoveAll(B->last);
        ary_Alloc(B->last) = u32(n);
        processed=true;
    } else if (A && B && A->type == algo_lib_RegxToken_type_lparen && B->type == algo_lib_RegxToken_type_expr) {
        // create rparen state, needed for the capturegroup
        int n=state_N(regx);
        algo_lib::RegxState &state=NewState(regx,algo_lib::RegxOp(algo_lib_RegxOp_rparen,0,0));
        state.op.imm=state_qFind(regx,A->first).op.imm;// copy capture group
        Connect(regx, *A, B->first);
        Connect(regx, *B, n);
        A->type = algo_lib_RegxToken_type_expr;
        ary_RemoveAll(A->last);
        ary_Alloc(A->last) = u32(n);
        ary_expr_RemoveLast(regxparse);
        processed=true;
    }
    return processed;
}

// -----------------------------------------------------------------------------

static bool ZeroOrOne(algo_lib::RegxParse &regxparse) {
    algo_lib::Regx &regx = *regxparse.p_regx;
    bool processed = false;
    // the expression on top of the stack has one "first" state and several "last" (exit)
    // states, all of which lead to a match
    if (algo_lib::RegxExpr  *regx_expr = RegxExpr_Last(regxparse, algo_lib_RegxToken_type_expr)) {
        // create a new state that forks into the existing expression and straight through
        // to exit, and make it the expression's entry point
        int n = state_N(regx);
        algo_lib::RegxState &state=NewState(regx,algo_lib::RegxOp(algo_lib_RegxOp_true,0,0));
        // new state -> existing expression
        ary_Alloc(state.next) = u32(regx_expr->first);
        regx_expr->first = n;
        // add new state to the list of exit states
        ary_Alloc(regx_expr->last) = u32(n);
        processed = true;
    }
    return processed;
}

// -----------------------------------------------------------------------------

// Read the class that opens at index I into a new state and advance I to its closing
// ']', which RegxNormalize always writes.
static bool LeftBracket(algo_lib::RegxParse &regxparse, int &i) {
    algo_lib::RegxState &state = NewExprState(regxparse);
    i = RegxState_ReadStrptrChClass(state, regxparse.input, i+1);
    return true;
}

// -----------------------------------------------------------------------------

// Take the last expression on the stack and set its type to 'or'
static bool Or(algo_lib::RegxParse &regxparse) {
    bool processed = false;
    if (algo_lib::RegxExpr *regx_expr = RegxExpr_Last(regxparse,algo_lib_RegxToken_type_expr)) {
        regx_expr->type  = algo_lib_RegxToken_type_or;
        processed = true;
    }
    return processed;
}

// -----------------------------------------------------------------------------

static bool Backslash(algo_lib::RegxParse &regxparse, int &i) {
    bool processed = false;
    algo_lib::RegxState &state = NewExprState(regxparse);
    if (i < elems_N(regxparse.input)-1 && RegxState_ReadMacro(state, regxparse.input[i+1])) {
        if(trace_Get(regxparse.p_regx->flags)) prlog("processed escape character... result: "<<algo_lib::ToDbgString(state,state_N(*regxparse.p_regx)-1));
        i++;// read escaped char
        processed = true;
    }
    return processed;
}

// -----------------------------------------------------------------------------

// True when the escape \C stands for exactly one character, returned through OUT.
// It asks the macro reader itself, so no second list of escapes can disagree.
static bool SingleCharEscapeQ(char c, char &out) {
    algo_lib::RegxState state;
    bool ret = false;
    RegxState_ReadMacro(state,c);
    if (ary_N(state.ch_class) == 1) {
        u16 R = ary_qFind(state.ch_class,0);
        ret = ChRangeEnd(R) == ChRangeBeg(R)+1;
        out = char(ChRangeBeg(R));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Read BODY, an expression in canonical form where every bare punctuation character is
// an operator, as a fixed string with an optional ".*" at either end.  LIT receives
// the string; BEG and END report a ".*" at that end.  Most compiled expressions have
// this shape: an acr or sql pattern "%Regx%" arrives as ".*Regx.*" and reduces to a
// four-character search, which is faster than the NFA's test of every state against every
// character (a leading ".*" keeps every state alive).  Return false for anything else.
static bool FixedStringQ(algo::strptr body, algo::cstring &lit, bool &beg, bool &end) {
    int n = body.n_elems;
    bool ret = true;
    ch_RemoveAll(lit);
    beg = n >= 2 && body[0]=='.' && body[1]=='*';
    end = false;
    int i = beg ? 2 : 0;
    while (i < n && ret) {
        char c = body[i];
        char single = 0;
        if (c=='.' && i+2==n && body[i+1]=='*') {
            end = true;
            i = n;
        } else if (c=='\\' && i+1 < n && SingleCharEscapeQ(body[i+1],single)) {
            lit << single;
            i += 2;
        } else if (algo_lib::RegxPunctQ(c)) {
            ret = false;
        } else {
            lit << c;
            i++;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Record on REGX that its expression reduces to a search for fixed string LIT.  BEG
// and END say a ".*" stood at that end, so the string may sit anywhere from there.
// FULL says the expression matches the whole subject; a search lets the string sit
// anywhere at both ends.
static void SetFixed(algo_lib::Regx &regx, algo::strptr lit, bool beg, bool end, bool full) {
    fixed_Set(regx.flags,true);
    anchorbeg_Set(regx.flags,full && !beg);
    anchorend_Set(regx.flags,full && !end);
    regx.lit = lit;
}

// -----------------------------------------------------------------------------

// Return the state of the only arc in ARC, or -1.
static int SingleOutput(algo::U32Ary &arc) {
    return ary_N(arc)==1 ? int(ary_qFind(arc,0)) : -1;
}

// Calculate whether REGX matches a literal string: each state matches one character
// and has one output arc, and true states are allowed if they consume nothing.  The
// original expression must also match the rewritten one, so the raw string handed to
// Regx is the one matching.
static void CalcLiteral(algo_lib::Regx &regx) {
    int i=0;//start state
    if (state_N(regx)>0) {
        tempstr newstr;
        while (i!=-1) {
            algo_lib::RegxState &state=state_qFind(regx,i);
            if (state.op.op == algo_lib_RegxOp_char) {
                newstr << char(state.op.imm);
            } else if (state.op.op==algo_lib_RegxOp_true && state.op.consume==0) {
                // allow -- simple branch
            } else if (state.op.op==algo_lib_RegxOp_accept && state.op.imm==0) {// end-of-string accept
                // expr could be "[a]" but we don't want to rewrite it
                literal_Set(regx.flags, newstr==regx.expr);
                break;
            } else {
                return;// not literal -- char range etc.
            }
            i = SingleOutput(state.next);
        }
    }
}

// -----------------------------------------------------------------------------

// Replace each arc into a branch state with that state's own arcs, in its place, while
// the state taking them keeps at most 4 arcs, so a match steps over most branch states
// and the arcs stay linear in the pattern.  A branch state only forwards the match, so
// every path stays; the arcs keep their order, and a target already present keeps its
// first, highest-priority place (ArcAdd).  An lparen or rparen records a group, and stays.
static void SpliceBranch(algo_lib::Regx &regx) {
    algo::U32Ary arc;
    ind_beg(algo_lib::regx_state_curs,state,regx) {
        u32 self = u32(ind_curs(state).index);
        int nsplice = 0;
        bool change = true;
        while (change && nsplice < 4) {
            change = false;
            i64 at = -1;
            ind_beg(algo::U32Ary_ary_curs,to,state.next) {
                algo_lib::RegxState &other = state_qFind(regx, to);
                if (at == -1 && to != self && BranchQ(other.op) && ary_N(state.next) - 1 + ary_N(other.next) <= 4) {
                    at = ind_curs(to).index;
                }
            }ind_end;
            if (at != -1) {
                algo_lib::RegxState &other = state_qFind(regx, ary_qFind(state.next, at));
                ary_RemoveAll(arc);
                ind_beg(algo::U32Ary_ary_curs,to,state.next) {
                    if (ind_curs(to).index == at) {
                        ind_beg(algo::U32Ary_ary_curs,to2,other.next) {
                            ArcAdd(arc, to2);
                        }ind_end;
                    } else {
                        ArcAdd(arc, to);
                    }
                }ind_end;
                ary_Setary(state.next, arc);
                nsplice++;
                change = true;
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// parse regex string
static void Parse(algo_lib::RegxParse &regxparse) {
    algo_lib::Regx &regx = *regxparse.p_regx;
    // create start state, #0 by convention
    NewExprState(regxparse,algo_lib::RegxOp(algo_lib_RegxOp_true,0,0));
    ary_expr_qFind(regxparse,0).type = algo_lib_RegxToken_type_start;
    for (int i=0; i<elems_N(regxparse.input); i++) {
        bool processed = false;
        char c = regxparse.input[i];
        switch(c) {
        case '*':
            processed = ZeroOrMore(regxparse);
            break;
        case '+':
            processed = OneOrMore(regxparse);
            break;
        case '?':
            processed = ZeroOrOne(regxparse);
            break;
        case '|':
            Reduce(regxparse,algo_lib_RegxToken_type_expr);
            processed = Or(regxparse);
            break;
        case '(':
            Reduce(regxparse,algo_lib_RegxToken_type_expr);
            processed = LeftParen(regxparse);
            break;
        case ')':
            Reduce(regxparse,algo_lib_RegxToken_type_or);
            processed = RightParen(regxparse);
            break;
        case '\\':
            Reduce(regxparse,algo_lib_RegxToken_type_expr);
            processed = Backslash(regxparse,i);
            break;
        case '.':
            {
                Reduce(regxparse,algo_lib_RegxToken_type_expr);
                NewExprState(regxparse,algo_lib::RegxOp(algo_lib_RegxOp_true,1,0));
                processed = true;
            }
            break;
        case '^':
            {
                Reduce(regxparse,algo_lib_RegxToken_type_expr);
                NewExprState(regxparse,algo_lib::RegxOp(algo_lib_RegxOp_stringbeg,0,0));
                processed=true;
            }
            break;
        case '$':
            {
                Reduce(regxparse,algo_lib_RegxToken_type_expr);
                NewExprState(regxparse,algo_lib::RegxOp(algo_lib_RegxOp_stringend,0,0));
                processed=true;
            }
            break;
        case '[':
            Reduce(regxparse,algo_lib_RegxToken_type_expr);
            processed=LeftBracket(regxparse,i);// adjusts i
            break;
        case ']':
            // the real right bracket was eaten by LeftBracket; this is a sole character
            break;
        default:
            break;
        }
        if (!processed) {// don't know what to do with this char -- take it verbatim
            Reduce(regxparse,algo_lib_RegxToken_type_expr);
            NewExprState(regxparse,algo_lib::RegxOp(algo_lib_RegxOp_char,1,u8(c)));
        }
        if (trace_Get(regx.flags)) {
            TraceParse(regxparse,i,0);
        }
    }
    Reduce(regxparse,algo_lib_RegxToken_type_or);
    NewExprState(regxparse,algo_lib::RegxOp(algo_lib_RegxOp_accept,0,0));
    Reduce(regxparse,algo_lib_RegxToken_type_start);// ultimate reduce
    if (ary_expr_N(regxparse)>1) {
        // could not reduce the expression stack, probably an unmatched parenthesis
        valid_Set(regx.flags,false);
    }
    ind_beg(algo_lib::regx_state_curs,state,regx) {
        OptimizeChClass(state);
    }ind_end;
    CalcLiteral(regx);
    CalcAcceptsAllQ(regx);
    SpliceBranch(regx);
    regx.ngroup = regxparse.nextgroup;
    if (trace_Get(regx.flags)) {
        TraceParse(regxparse,0,1);
    }
}

// -----------------------------------------------------------------------------

// A regx expression does not record which function read it (sql, shell, classic, acr,
// partial, full), so print back the original expression as read.
void algo_lib::Regx_Print(algo_lib::Regx &regx, algo::cstring &lhs) {
    // copout -- printing regx as it was read
    lhs << regx.expr;
}

void algo_lib::RegxState_Print(algo_lib::RegxState &state, algo::cstring &lhs) {
    lhs << ToDbgString(state,-1);
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------

// The positions at which each group opened and closed, on the path that reached state
// IDX: slot 2g opens group g, slot 2g+1 closes it, and -1 marks neither yet.  A position
// belongs to a path, not to a state: one state stands on many paths, so the matcher
// keeps the positions of the path with the highest priority that reached the state at
// this character (ScanString).  The room is taken only when the caller asked for the
// groups.
// RegxM.slot holds two halves of NSTATE runs each: HALF is the one of this character
// or the one of the next.
static i32 *SlotAry(algo_lib::RegxM &regxm, int nslot, i64 nstate, int half, u32 idx) {
    return &slot_qFind(regxm, (half*nstate + i64(idx))*nslot);
}

// -----------------------------------------------------------------------------

// Copy the group positions of state FROM in half FROMHALF to state TO in half TOHALF.
static void CopySlot(algo_lib::RegxM &regxm, int nslot, i64 nstate, int fromhalf, u32 from, int tohalf, u32 to) {
    i32 *src = SlotAry(regxm,nslot,nstate,fromhalf,from);
    i32 *dst = SlotAry(regxm,nslot,nstate,tohalf,to);
    frep_(k,nslot) {
        dst[k] = src[k];
    }
}

// -----------------------------------------------------------------------------

// True when state ID's test passes at character CH, at index CH_INDEX of TEXT.  An lparen
// or rparen records its position in POS, the path's slots.
static bool StateTestQ(algo_lib::Regx &regx, algo_lib::RegxState &state, u32 id, u16 ch, int ch_index, const algo::strptr &text, i32 *pos) {
    bool test = false;
    switch (state.op.op) {
    case algo_lib_RegxOp_charrange: {
        ind_beg(algo::U16Ary_ary_curs,r,state.ch_class) {
            if (ChRangeContains(r,ch)) {
                test=true;
                break;
            }
        }ind_end;
    }break;
    case algo_lib_RegxOp_char: {
        test = ch == state.op.imm;
    }break;
    case algo_lib_RegxOp_true: {
        test = true;
    }break;
    case algo_lib_RegxOp_accept: {
        // imm = always accept?
        test = state.op.imm==1 ? true : ch_index==text.n_elems;
    }break;
    case algo_lib_RegxOp_lparen: {
        test = true;
        if (pos) {
            pos[state.op.imm*2]   = ch_index;
            pos[state.op.imm*2+1] = -1;
        }
    }break;
    case algo_lib_RegxOp_rparen: {
        test = true;
        if (pos) {
            pos[state.op.imm*2+1] = ch_index;
        }
    }break;
    case algo_lib_RegxOp_stringbeg: {
        test = ch_index==0;
    }break;
    case algo_lib_RegxOp_stringend: {
        test = ch_index==text.n_elems;
    }break;
    }
    if (trace_Get(regx.flags)) {
        prlog("  "
              <<ToDbgString(state,id)
              <<Keyval("test",test));
    }
    return test;
}

// -----------------------------------------------------------------------------

// Append ID to ARY.
// cpp.accessor: the generated ary_Alloc of algo.U32Ary is out of line, and the matcher
// appends a few times per state per character.
static inline void Push(algo::U32Ary &ary, u32 id) {
    ary_Reserve(ary, 1);
    ary.ary_elems[ary.ary_n] = id;
    ary.ary_n++;
}

// -----------------------------------------------------------------------------

// Test state IDX, reached from state PARENT, at index CH_INDEX of TEXT, unless a walk of
// higher priority tested it at this character, and set RET when it accepts.  A passing
// state that consumes nothing pushes its arcs on RegxM.stack, the first arc on top, and
// one that consumes puts its arcs on next_char.  With NSLOT group slots, IDX takes
// PARENT's positions from half CUR of RegxM.slot, and passes them on.
static void VisitState(algo_lib::Regx &regx, const algo::strptr &text, int ch_index, int nslot, int cur, u32 idx, u32 parent, bool &ret) {
    algo_lib::RegxM &regxm = algo_lib::_db.regxm;
    if (!ary_GetBit(regxm.visited, idx)) {
        i64 nstate = regx.state_n;
        u16 ch = ch_index < text.n_elems ? u8(text.elems[ch_index]) : 0xffff;
        ary_SetBit(regxm.visited, idx);
        Push(regxm.seen, idx);
        if (nslot > 0 && parent != idx) {
            CopySlot(regxm,nslot,nstate,cur,parent,cur,idx);
        }
        algo_lib::RegxState &state = state_qFind(regx, idx);
        i32 *pos = nslot > 0 ? SlotAry(regxm,nslot,nstate,cur,idx) : NULL;
        bool test = StateTestQ(regx,state,idx,ch,ch_index,text,pos);
        if (test && state.op.op == algo_lib_RegxOp_accept) {
            ret = true;
            frep_(g,nslot/2) {
                bool closed = pos[g*2] != -1 && pos[g*2+1] != -1;
                ary_Alloc(regxm.matchrange) = closed ? algo::i32_Range(pos[g*2],pos[g*2+1]) : algo::i32_Range(-1,-1);
            }
        } else if (test && state.op.consume) {
            ind_beg(algo::U32Ary_ary_curs,id,state.next) {
                if (!ary_GetBit(regxm.nextseen, id)) {
                    ary_SetBit(regxm.nextseen, id);
                    Push(regxm.next_char, id);
                    if (nslot > 0) {
                        CopySlot(regxm,nslot,nstate,cur,idx,1-cur,id);
                    }
                }
            }ind_end;
        } else if (test) {
            for (i64 a = ary_N(state.next) - 1; a >= 0; a--) {
                u32 id = ary_qFind(state.next, a);
                if (!ary_GetBit(regxm.visited, id)) {
                    Push(regxm.stack, id);
                    if (nslot > 0) {
                        Push(regxm.stack, idx);
                    }
                }
            }
        }
    }
}

// -----------------------------------------------------------------------------

// True when REGX matches TEXT.  The matcher runs every path at once (a Pike VM).
// The arcs of a state are in priority order: an alternation tries its left side first,
// and a star, plus or question mark its body before the exit.  At each character the
// front holds the states the previous character reached, in priority order.  Each
// front state in turn starts a depth-first walk that tests it and follows the arcs of
// every state it passes that consumes nothing, in arc order; a passing state that
// consumes the character puts its arcs on the next front.  A state is tested at most
// once per character, by the walk of highest priority that reaches it, and that walk's
// group positions are the ones it keeps.  So each character costs a step per state
// reached plus one per arc followed, a cycle of states that consume nothing, as "()*"
// makes, drains after one visit, and the first accept the walks reach reports the
// groups of the path with the highest priority.
// A search for a part of TEXT (fullmatch off) starts a new path at the start state at
// every character, after every older path, so of two paths that accept at the same
// character, the one that began first wins.
static bool ScanString(algo_lib::Regx &regx, const algo::strptr &text) {
    algo_lib::RegxM &regxm = algo_lib::_db.regxm;// temporary matching context
    bool capture = capture_Get(regx.flags);
    bool search = !fullmatch_Get(regx.flags);
    bool ret = false;
    ary_RemoveAll(regxm.matchrange);
    ary_RemoveAll(regxm.front);
    ary_RemoveAll(regxm.next_char);
    ary_RemoveAll(regxm.seen);
    ary_RemoveAll(regxm.stack);
    ary_RemoveAll(regxm.visited);
    ary_RemoveAll(regxm.nextseen);
    ary_ExpandBits(regxm.visited,regx.state_n);
    ary_ExpandBits(regxm.nextseen,regx.state_n);
    int nslot = capture ? regx.ngroup*2 : 0;
    i64 nstate = regx.state_n;
    int cur = 0;// half of RegxM.slot for this character
    slot_RemoveAll(regxm);
    if (nslot > 0) {
        slot_AllocNVal(regxm, 2*nstate*nslot, -1);
    }
    ary_Alloc(regxm.front) = 0;
    int ch_index=0;
    bool done = false;
    while (!done) {
        u16 ch=ch_index < text.n_elems ? u8(text.elems[ch_index]) : 0xffff;
        if (trace_Get(regx.flags)) {
            prlog("scanning"
                  <<Keyval("ch_index",ch_index)
                  <<Keyval("ch",ch));
        }
        for (i64 k = 0; k < ary_N(regxm.front) && !ret; k++) {
            // a front state carries its own positions, so it is its own parent
            u32 root = ary_qFind(regxm.front, k);
            VisitState(regx,text,ch_index,nslot,cur,root,root,ret);
            while (ary_N(regxm.stack) > 0 && !ret) {
                u32 parent = ary_qLast(regxm.stack);
                if (nslot > 0) {
                    ary_RemoveLast(regxm.stack);
                }
                u32 idx = ary_qLast(regxm.stack);
                ary_RemoveLast(regxm.stack);
                VisitState(regx,text,ch_index,nslot,cur,idx,parent,ret);
            }
        }
        if (trace_Get(regx.flags)) {
            prlog("  result"
                  <<Keyval("seen",algo_lib::ToDbgString(regxm.seen))
                  <<Keyval("next",algo_lib::ToDbgString(regxm.next_char)));
        }
        // new char -> reopen every state
        ind_beg(algo::U32Ary_ary_curs,id,regxm.seen) {
            ary_ClearBit(regxm.visited, id);
        }ind_end;
        ary_RemoveAll(regxm.seen);
        ary_RemoveAll(regxm.stack);
        done = ret || ch_index >= text.n_elems || (ary_N(regxm.next_char) == 0 && !search);
        if (!done) {
            algo::TSwap(regxm.front, regxm.next_char);
            ary_RemoveAll(regxm.next_char);
            ind_beg(algo::U32Ary_ary_curs,id,regxm.front) {
                ary_ClearBit(regxm.nextseen, id);
            }ind_end;
            cur = 1-cur;
            ch_index++;
            // a search starts a new path at every character, after every older path
            if (search) {
                ary_Alloc(regxm.front) = 0;
                if (nslot > 0) {
                    i32 *pos = SlotAry(regxm,nslot,nstate,cur,0);
                    frep_(g,nslot) {
                        pos[g] = -1;
                    }
                }
            }
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Locate in TEXT the fixed string REGX reduces to and return its range, or an empty
// range at -1 when absent.  The anchoring picks the search: pinned at both ends the
// subject equals it, at one end it begins or ends with it, at neither it may sit
// anywhere.
static algo::i32_Range FixedMatchQ(algo_lib::Regx &regx, algo::strptr text) {
    algo::i32_Range ret(-1,-1);
    algo::strptr lit = regx.lit;
    bool beg = anchorbeg_Get(regx.flags);
    bool end = anchorend_Get(regx.flags);
    if (beg && end) {
        if (lit == text) {
            ret = algo::i32_Range(0,text.n_elems);
        }
    } else if (beg) {
        if (StartsWithQ(text,lit)) {
            ret = algo::i32_Range(0,lit.n_elems);
        }
    } else if (end) {
        if (EndsWithQ(text,lit)) {
            ret = algo::i32_Range(text.n_elems-lit.n_elems,text.n_elems);
        }
    } else if (lit.n_elems == 0) {
        ret = algo::i32_Range(0,0);
    } else {
        i64 at = FindFrom(text,lit,0,true);
        if (at != -1) {
            ret = algo::i32_Range(int(at),int(at)+lit.n_elems);
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Check if REGX matches TEXT, return result
bool algo_lib::Regx_Match(algo_lib::Regx &regx, algo::strptr text) {
    bool ret = false;
    if (fixed_Get(regx.flags)) {
        algo::i32_Range at = FixedMatchQ(regx,text);
        ret = at.beg != -1;
        if (ret && capture_Get(regx.flags)) {
            ary_RemoveAll(_db.regxm.matchrange);
            ary_Alloc(_db.regxm.matchrange) = at;
        }
    } else if (accepts_all_Get(regx.flags)) {
        ret = true;
    } else if (regx.state_n==0) {
        ret = text.n_elems==0;// can only match empty stringh
    } else {
        ret = ScanString(regx,text);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Find REGX in TEXT and return the range of matching chars, or an empty range.  REGX
// must be parsed with "full:N".
algo::i32_Range algo_lib::Regx_Find(algo_lib::Regx &regx, algo::strptr text, int start DFLTVAL(0)) {
    algo::i32_Range ret;
    capture_Set(regx.flags,true);
    algo::strptr suffix = RestFrom(text,start);
    if (fixed_Get(regx.flags)) {
        algo::i32_Range at = FixedMatchQ(regx,suffix);
        if (at.beg != -1) {
            ret = algo::i32_Range(at.beg+start, at.end+start);
        }
    } else if (Regx_Match(regx,suffix)) {
        // accepts_all skips regular scanning so add a match manually
        if (accepts_all_Get(regx.flags)) {
            ary_RemoveAll(_db.regxm.matchrange);
            ary_Alloc(_db.regxm.matchrange) = algo::i32_Range(0,suffix.n_elems);
        }
        // shifit the match by START
        if (ary_N(_db.regxm.matchrange)>0) {
            ret=ary_qFind(_db.regxm.matchrange,0);
            ret.beg += start;
            ret.end += start;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// True when PATTERN fits the longest pattern this process compiles to states
// (algo_lib::_db.max_regx_len, 0 for any).  A server that compiles a pattern a peer sent
// sets the bound, since matching costs a step per live state per character, and a pattern
// of 60000 `%` against a thousand names takes most of a minute.
bool algo_lib::RegxLenFitQ(algo::strptr pattern) {
    return algo_lib::_db.max_regx_len <= 0 || ch_N(pattern) <= algo_lib::_db.max_regx_len;
}

// Compile INPUT, a pattern of regx style STYLE, into REGX.  FULL makes the pattern
// match a whole subject; without it the pattern matches any part.
// The pattern passes through two translators that amc writes from amcdb: the rewrite
// of its style into the default syntax, and the normalizer, which escapes every
// character that means itself and settles each malformed shape.  A browser runs the
// same translators in TypeScript (ts/gen/algo_lib_regx.ts), so both match the same
// strings.  A pattern the normalizer finds invalid, such as an unclosed group, leaves
// REGX marked invalid, and it matches nothing; so does one longer than the process
// compiles (RegxLenFitQ), which also sets algo_lib::_db.errtext to algo_lib.regx_too_long.
void algo_lib::Regx_ReadStyle(algo_lib::Regx &regx, algo::strptr input, algo_lib::RegxStyle style, bool full) {
    valid_Set(regx.flags,true);
    literal_Set(regx.flags,false);
    accepts_all_Set(regx.flags,false);
    fixed_Set(regx.flags,false);
    fullmatch_Set(regx.flags,full);
    state_RemoveAll(regx);
    ch_RemoveAll(regx.lit);
    regx.style = style;
    regx.expr = input;
    if (regx.style.value == algo_lib_RegxStyle_literal) {
        literal_Set(regx.flags,full);
        SetFixed(regx,input,false,false,full);
    } else {
        tempstr dflt;
        RegxRewrite(input,style,dflt);
        tempstr body;
        valid_Set(regx.flags,RegxNormalize(dflt,body) && RegxLenFitQ(input));
        if (!RegxLenFitQ(input)) {
            algo_lib::_db.errtext = tempstr() << "algo_lib.regx_too_long"
                                              << Keyval("n_byte", ch_N(input))
                                              << Keyval("max_regx_len", algo_lib::_db.max_regx_len)
                                              << Keyval("comment", "this process compiles a pattern of at most max_regx_len bytes, since matching costs a step per state per character");
        }
        if (!valid_Get(regx.flags)) {
            // an invalid pattern compiles to an empty class, which matches nothing
            body = "[]";
        }
        tempstr lit;
        bool beg = false;
        bool end = false;
        if (FixedStringQ(body,lit,beg,end)) {
            SetFixed(regx,lit,beg,end,full);
        }
        // a search wraps the body in group 0 and accepts any suffix after it; the matcher
        // starts a path at every character in place of a leading ".*" (ScanString)
        tempstr regx_str;
        if (!full) {
            regx_str << "(";
        }
        regx_str << body;
        if (!full) {
            regx_str << ").*";
        }
        algo_lib::RegxParse regxparse;
        regxparse.input = regx_str;
        regxparse.p_regx = &regx;
        ::Parse(regxparse);
    }
}

// -----------------------------------------------------------------------------

// Parse INPUT as a regex into REGX.  Supports:
// \n,\r,\t,\a,\e,\v,\f   escaped chars
// [..]                   char range, possibly negated
// $, ^                   anchors
// .                      any char
// *, +                   repetition, one or more
// (..)                   precedence grouping and capture groups
// \d,\D,\w,\W,\s,\S      macros
void algo_lib::Regx_ReadDflt(algo_lib::Regx &regx, algo::strptr input) {
    Regx_ReadStyle(regx, input, algo_lib_RegxStyle_default, true);
}
void algo_lib::Regx_ReadShell(algo_lib::Regx &regx, algo::strptr input, bool full) {
    Regx_ReadStyle(regx,input,algo_lib_RegxStyle_shell,full);
}
void algo_lib::Regx_ReadSql(algo_lib::Regx &regx, algo::strptr input, bool full) {
    Regx_ReadStyle(regx,input,algo_lib_RegxStyle_sql,full);
}
void algo_lib::Regx_ReadAcr(algo_lib::Regx &regx, algo::strptr input, bool full) {
    Regx_ReadStyle(regx,input,algo_lib_RegxStyle_acr,full);
}
// Set REGX to match string INPUT literally
void algo_lib::Regx_ReadLiteral(algo_lib::Regx &regx, algo::strptr input) {
    Regx_ReadStyle(regx,input,algo_lib_RegxStyle_literal,true);
}
// Return the canonical form of PATTERN, a pattern of style STYLE, and set VALID to
// whether the normalizer accepts it.
static tempstr RegxCanon(algo::strptr pattern, algo_lib::RegxStyle style, bool &valid) {
    tempstr dflt;
    tempstr body;
    algo_lib::RegxRewrite(pattern, style, dflt);
    valid = algo_lib::RegxNormalize(dflt, body);
    return body;
}

// True when PATTERN, a pattern of style STYLE, is valid as it stands and wrapped in one
// group, the two forms a caller passes on, and composes: an alternative joined after it
// stays an alternative.  A pattern that leaves a class, a group or an escape open, as
// "[a" does, reads alone as literal characters, and a later "b]" would close it, so the
// check joins the closers ")]" after PATTERN and requires the canonical form to be the
// two forms joined.
static bool RegxAltValidQ(algo::strptr pattern, algo_lib::RegxStyle style) {
    bool bare = false;
    bool group = false;
    bool joinvalid = false;
    bool closevalid = false;
    tempstr body(RegxCanon(pattern, style, bare));
    RegxCanon(tempstr() << "(" << pattern << ")", style, group);
    tempstr joined(RegxCanon(tempstr() << pattern << "|)]", style, joinvalid));
    tempstr close(RegxCanon(")]", style, closevalid));
    tempstr expect;
    expect << body << "|" << close;
    return bare && group && joined == expect;
}

// -----------------------------------------------------------------------------

// Add TERM, a pattern of style STYLE, as one alternative of a selection that ALT holds as
// a list of patterns, each its alternatives joined by `|`.  TERM must form a valid
// pattern alone (RegxAltValidQ), so alternatives compose.  TERM joins the last pattern
// while the joined pattern stays within 64 KiB, and else starts a new one, so each
// pattern, wrapped in a group or a flag, fits one argument of a child's command line,
// which Linux caps at 128 KB.  A caller runs one command or one match per pattern of
// ALT.  A TERM that forms no valid pattern alone, or passes 64 KiB alone, leaves ALT as
// it was, sets algo_lib::_db.errtext to algo_lib.regx_alt_term, and returns false; the
// caller refuses the run, since a pattern that selects nothing would let its tool run
// over no rows and succeed.
bool algo_lib::RegxAltAppend(algo::StringAry &alt, algo::strptr term, algo_lib::RegxStyle style) {
    i64 max_byte = 65536;
    algo::cstring *last = ary_Last(alt);
    bool ret = ch_N(term) <= max_byte && RegxAltValidQ(term, style);
    if (ret && last && ch_N(*last) + 1 + ch_N(term) <= max_byte) {
        *last << "|" << term;
    } else if (ret) {
        ary_Alloc(alt) = term;
    } else {
        algo_lib::_db.errtext = tempstr() << "algo_lib.regx_alt_term"
                                          << Keyval("term", ch_FirstN(term, 64))
                                          << Keyval("n_byte", ch_N(term))
                                          << Keyval("comment", "the term alone forms no valid pattern: it is malformed, or passes 64 KiB");
    }
    return ret;
}

bool algo_lib::Regx_ReadStrptrMaybe(algo_lib::Regx &regx, algo::strptr input) {
    Regx_ReadSql(regx,input,true);
    return true;
}

// -----------------------------------------------------------------------------

// Print the state numbers of ARC, comma-separated, for a trace.
algo::tempstr algo_lib::ToDbgString(algo::U32Ary &arc) {
    algo::tempstr ret;
    algo::ListSep ls(",");
    ind_beg(algo::U32Ary_ary_curs,state,arc) {
        ret<<ls<<state;
    }ind_end;
    return ret;
}

static void ShowChar(int ch, cstring &out) {
    out << int(ch);
    out << "(";
    algo::char_PrintCppSingleQuote(ch, out);
    out << ")";
}

algo::tempstr algo_lib::ToDbgString(algo_lib::RegxState &state, int index) {
    algo::tempstr out;
    if (index!=-1) {
        out << "state #"<<index<<" ";
    }
    if (state.op.op==algo_lib_RegxOp_char) {
        ShowChar(state.op.imm,out);
    } else if (state.op.op==algo_lib_RegxOp_charrange) {
        algo::ListSep ls(", ");
        ind_beg(algo::U16Ary_ary_curs,R,state.ch_class) {
            int beg=ChRangeBeg(R);
            int end=ChRangeEnd(R)-1;// inclusive
            out<<ls;
            ShowChar(beg,out);
            if (end>beg) {
                out<<"..";
                ShowChar(end,out);
            }
        }ind_end;
    }
    out << Keyval("op",state.op);
    out << Keyval("next",ToDbgString(state.next));
    return out;
}

algo::tempstr algo_lib::ToDbgString(algo_lib::Regx &regx) {
    return tempstr("Regx")
        <<Keyval("expr",regx.expr)
        <<Keyval("style",regx.style)
        <<Keyval("expr",regx.expr)
        <<Keyval("n_state",state_N(regx))
        <<Keyval("literal",literal_Get(regx.flags))
        <<Keyval("fixed",fixed_Get(regx.flags))
        <<Keyval("lit",regx.lit);
}

tempstr algo_lib::ToDbgString(algo_lib::RegxExpr *expr) {
    tempstr ret;
    if (expr) {
        ret << Keyval("type",expr->type)
            <<Keyval("first",expr->first)
            <<Keyval("last",ToDbgString(expr->last));
    } else {
        ret << "";
    }
    return ret;
}

tempstr algo_lib::ToDbgString(algo_lib::RegxParse &regxparse) {
    algo_lib::Regx &regx=*regxparse.p_regx;
    tempstr out;
    out<<"regx:"<<ToDbgString(regx)<<eol;
    ind_beg(algo_lib::regx_state_curs,state,regx) {
        out<<algo_lib::ToDbgString(state,ind_curs(state).index)<<eol;
    }ind_end;
    ind_beg(algo_lib::regxparse_ary_expr_curs,expr,regxparse) {
        out<<"expr #"<<ind_curs(expr).index<<": "<<algo_lib::ToDbgString(&expr)<<eol;
    }ind_end;
    return out;
}
