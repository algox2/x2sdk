// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2017-2019 NYSE | Intercontinental Exchange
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
// Target: amc (exe) -- Algo Model Compiler: generate code under include/gen and cpp/gen
// Exceptions: yes
// Source: cpp/amc/size.cpp -- Compute struct sizes
//

#include "include/amc.h"

// -----------------------------------------------------------------------------

static bool VardeclQ(strptr line) {
    return EndsWithQ(line,";") // split lines won't have ; at the end
        && !EndsWithQ(line,");") // function declaration
        && !EndsWithQ(line," const;") // also function
        && !EndsWithQ(line,"};")// enum
        ;
}

// -----------------------------------------------------------------------------

static int ComputeCtypeSize(amc::FCtype *ctype); // ignore:static_fwd_decl

// -----------------------------------------------------------------------------

// Largest alignment a csize row may declare; gen_compute_size rejects more.  RoundUp
// adds alignment-1 before masking, and NarrowSize keeps every accepted size
// MaxAlignment-1 bytes below i32 max, so the sum cannot overflow.
static const u32 MaxAlignment = 16;

// -----------------------------------------------------------------------------

// SIZE stays below the NarrowSize cap, so size+alignment-1 cannot overflow i64.
// ALIGNMENT is a power of two at most MaxAlignment: gen_compute_size rejects any csize
// row outside that range, and computed alignments only propagate csize values.
static i64 RoundUp(i64 size, int alignment) {
    return (size+alignment-1) & ~i64(alignment-1);
}

// -----------------------------------------------------------------------------

// Narrow a computed byte size or array bound to i32.  Size arithmetic multiplies i32
// values, so a valid schema can produce a product beyond i32 (a 65536-byte struct in
// an Inlary of 65537 wrapped to 65536 and shipped as a bogus Ctypelen with exit code
// 0).  Report an error and return 0, the bad-size marker (callers mark the ctype
// size_unknown).  The cap leaves headroom for RoundUp/PadToAlignment.
static int NarrowSize(i64 size, const strptr &src) {
    if (size < 0 || size > 0x7fffffff-i64(MaxAlignment-1)) {
        prerr("amc.size_overflow"
              << Keyval("src",src)
              << Keyval("size",size)
              << Keyval("comment","computed size does not fit in i32"));
        algo_lib::_db.exit_code=1;
        size = 0;
    }
    return int(size);
}

// -----------------------------------------------------------------------------

static void PadToAlignment(amc::FCtype &ctype, int alignment) {
    u32_UpdateMax(ctype.alignment, alignment);
    int padding = alignment==1 ? 0 : int(RoundUp(ctype.totsize_byte,alignment))-ctype.totsize_byte;
    ctype.n_padbytes += padding;
    ctype.totsize_byte += padding;
}

// -----------------------------------------------------------------------------

// Place member NAME of type FTYPE, MULTIPLE elements, at the end of CTYPE, aligned as ALIGNTYPE
// when the member states one (alignas) and as FTYPE otherwise.  The alignment is read after FTYPE
// is sized: a type sized later than the struct that holds it has none before.
// Record its offset on amc.FField.offset and add the algo_assert(_offset_of(...)) line
// that holds C++ to it to CTYPE's SizeCheck, so a projected layout and the compiler
// agree or the C++ build fails.
static void CountStructField(amc::FCtype &ctype, strptr name, amc::FCtype *ftype, int multiple, amc::FCtype *aligntype) {
    ComputeCtypeSize(ftype);
    int alignment = aligntype ? aligntype->alignment : ftype->alignment;
    if (ftype->size_unknown) {
        // won't know the size!
        ctype.size_unknown=true;
        // allow user to debug this occurence with -v
        prerr("amc.size_unknown_recursive"
              << Keyval("ctype",ctype.ctype)
              << Keyval("field",name)
              << Keyval("fieldtype",ftype->ctype)
              << Keyval("field_is_extern",ftype->c_cextern)
              << Keyval("comment", "size of field unknown, recursively propagated to the type"));
        algo_lib::_db.exit_code=1;
    } else {
        PadToAlignment(ctype, ctype.c_pack ? 1 : alignment);
        // do we really want offsetof?? too voluminous
        ctype.sizecheck << "algo_assert(_offset_of("<<ctype.cpp_type<<","<<name<<") == "<<ctype.totsize_byte<<");\n";
        // the offset the assert above holds C++ to is the one a projected layout states
        if (amc::FField *field = amc::ind_field_Find(tempstr() << ctype.ctype << "." << name)) {
            field->offset = ctype.totsize_byte;
        }
        // zero-size fields are not allowed because the addresses of any 2 fields must differ,
        // so an empty field gains a byte
        i64 size = ctype.totsize_byte + (ftype->totsize_byte == 0 ? i64(1) : i64(ftype->totsize_byte) * multiple);
        int newsize = NarrowSize(size, tempstr()<<ctype.ctype<<"."<<name);
        if (newsize == 0) {
            ctype.size_unknown = true;
        } else {
            ctype.totsize_byte = newsize;
        }
    }
}

// -----------------------------------------------------------------------------

static amc::FCtype *LookupCppType(strptr s) {
    tempstr fieldtype(s);
    Replace(fieldtype,"::",".");
    // handle pointers as u64
    return EndsWithQ(fieldtype,"*")
        ? amc::_db.c_u64
        : amc::ind_ctype_Find(fieldtype);
}

// -----------------------------------------------------------------------------

// parse a compile time constant: a+b, sizeof(a) * b, or a
static int ParseCompileTimeConst(strptr s) {
    int idx=0;
    int ret=0;
    if ((idx=FindChar(s,'*'))!=-1) {
        strptr left=TrimmedRight(FirstN(s,idx));
        strptr right=TrimmedLeft(RestFrom(s,idx+1));
        ret= NarrowSize(i64(ParseCompileTimeConst(left)) * ParseCompileTimeConst(right), s);
    } else if ((idx=FindChar(s,'+'))!=-1) {
        strptr left=TrimmedRight(FirstN(s,idx));
        strptr right=TrimmedLeft(RestFrom(s,idx+1));
        int sizeleft = ParseCompileTimeConst(left);
        int sizeright = ParseCompileTimeConst(right);
        // zero = bad size, respect that
        ret= sizeleft > 0 && sizeright > 0 ? NarrowSize(i64(sizeleft) + sizeright, s) : 0;
    } else if (StartsWithQ(s,"sizeof(")) {
        strptr arg=Trimmed(Pathcomp(s,"(LR)RL"));
        amc::FCtype *ctype=LookupCppType(arg);
        ret= ctype ? ComputeCtypeSize(ctype) : 0;
    } else if (StartsWithQ(s,"sizeu128(")) {
        strptr args=Trimmed(Pathcomp(s,"(LR)RL"));
        strptr arg1=Trimmed(Pathcomp(args,",LL"));
        strptr arg2=Trimmed(Pathcomp(args,",RR"));
        amc::FCtype *ctype=LookupCppType(arg1);
        int size=ctype ? ComputeCtypeSize(ctype) : 0;
        int n=ParseCompileTimeConst(arg2);
        ret = NarrowSize((i64(size)*n+15)/16, s);
    } else {
        ret = NarrowSize(ParseI64(s,0), s);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Parse the member declaration LINE (no comment, ';' included) into MEMBER: its element type, name,
// element count, and the type a raw-storage member states its alignment by, because its character
// element aligns to one.  Return FALSE when LINE declares no member.  The caller sizes the element
// type.
static bool ParseMember(strptr line, amc::MemberDecl &member) {
    line=Trimmed(line);// leading whitespace
    int index=FindStr(line,";");
    if (index!=-1) {
        line=FirstN(line,index);
        member.aligntype = NULL;
        if (StartsWithQ(line,"alignas(")) {
            member.aligntype = LookupCppType(Trimmed(Pathcomp(line,"(LR)LL")));
            line = TrimmedLeft(RestFrom(line, FindChar(line,')')+1));
        }
        member.fieldtype = Pathcomp(line," LL");
        member.name = Trimmed(Pathcomp(line," LR[LL"));
        member.strmultiple = Trimmed(Pathcomp(line,"[LR]RL"));
        member.multiple = member.strmultiple.n_elems ? ParseCompileTimeConst(member.strmultiple) : 1;
        member.ftype = LookupCppType(member.fieldtype);
        if (member.aligntype != NULL) {
            ComputeCtypeSize(member.aligntype);
        }
    }
    return index != -1;
}

static void ParseStructField(amc::FCtype &ctype, strptr line) {
    amc::MemberDecl member;
    if (ParseMember(line, member)) {
        if (!member.ftype || member.multiple==0) {
            verblog("amc.compute_size"
                    << Keyval("ctype",ctype.ctype)
                    << Keyval("fieldtype",member.fieldtype)
                    << Keyval("multiple",member.strmultiple)
                    << Keyval("line",line)
                    << Keyval("comment", "can't determine size -- unknown type or size expression is too complicated"));
            ctype.size_unknown=true;// complain
        } else {
            CountStructField(ctype,member.name,member.ftype,member.multiple,member.aligntype);
        }
    }
}

// -----------------------------------------------------------------------------

static strptr StripComment(strptr line) {
    int comment=FindStr(line,"//");
    if (comment != -1) {
        line=Trimmed(FirstN(line,comment));
    }
    return line;
}

// -----------------------------------------------------------------------------

static int CountCurly(strptr line, int ncurly) {
    if (EndsWithQ(line,"{")) {
        ncurly++;
    }
    if (EndsWithQ(line,"}")) {
        ncurly--;
    }
    return ncurly;
}

// -----------------------------------------------------------------------------

// Query whether CTYPE fields should be packed (field alignment=1)
bool amc::PackQ(amc::FCtype &ctype) {
    return ctype.c_pack != NULL;
}

// -----------------------------------------------------------------------------

// A plaindata ctype of at most this many bytes is passed by value; a larger one by
// const reference.  Sixteen bytes is two machine registers, where the platform ABI
// puts the boundary: a trivially copyable aggregate up to it is passed in registers,
// and a larger one in memory, where the caller builds the copy a reference would have
// avoided.  algo::strptr and algo::memptr sit on this boundary and are passed by value.
static const int MaxCheapCopySize = 16;

// -----------------------------------------------------------------------------

// Compute the byte size and alignment the schema declares for CTYPE and store both on
// it.  declared_size stays 0 when the schema does not determine the layout.
// gen_compute_size answers exactly by parsing the emitted struct, so it cannot run
// until every field tclass has emitted its members.  Cheap-copy must be settled
// earlier, because Argtype consults it while emitting signatures.  This walk uses
// only the schema: a csize row states the size of a type amc does not declare, and
// otherwise the size is the sum of members' sizes with alignment padding.
// A Val member contributes its type's declared size and a Ptr member a pointer.  A
// Base contributes nothing (gen_newfield_cbase cloned its fields); a Bitfld and a
// fldfunc occupy no storage.
// Every other reftype is laid out by its own generator, so such a member leaves the
// size undetermined and the containing type loses cheap-copy status.  Undetermined
// never claims a type smaller than it is.
// A ctype reached twice returns the stored size, so the walk is linear.  A ctype that
// contains itself by value reads as undetermined; gen_compute_size reports the cycle.
static void DeclareSize(amc::FCtype &ctype) {
    if (!amc::zs_sig_visit_InLlistQ(ctype)) {
        amc::zs_sig_visit_Insert(ctype);
        if (ctype.c_csize) {
            ctype.declared_size = ctype.c_csize->size;
            ctype.declared_alignment = ctype.c_csize->alignment;
        } else if (!ctype.c_cextern) {
            i64 size = 0;
            int alignment = 1;
            bool determined = true;
            ind_beg(amc::ctype_c_field_curs,field,ctype) {
                amc::FCtype *argtype = field.reftype == dmmeta_Reftype_reftype_Ptr
                    ? amc::_db.c_u64
                    : field.p_arg;
                bool nostorage = amc::FldfuncQ(field)
                    || field.c_bitfld
                    || field.reftype == dmmeta_Reftype_reftype_Base;
                bool counted = field.reftype == dmmeta_Reftype_reftype_Val
                    || field.reftype == dmmeta_Reftype_reftype_Ptr;
                if (nostorage) {
                    // stored elsewhere, or not stored at all
                } else if (!counted || !argtype) {
                    determined = false;
                } else {
                    DeclareSize(*argtype);
                    int fldalign = ctype.c_pack ? 1 : argtype->declared_alignment;
                    determined = determined && argtype->declared_size > 0;
                    size = RoundUp(size,fldalign) + argtype->declared_size;
                    i32_UpdateMax(alignment,fldalign);
                }
            }ind_end;
            size = RoundUp(size,alignment);
            if (determined && size > 0 && size <= 0x7fffffff) {
                ctype.declared_size = int(size);
                ctype.declared_alignment = alignment;
            }
        }
    }
}

// -----------------------------------------------------------------------------

// Determine which ctypes are cheap copy, passed to a function by value and not by
// const reference.  A ctype is cheap copy when copying it is a memcpy (plaindata) and
// small enough that the copy costs no more than a reference.  Both halves are
// computed from the ctype's contents, so nothing asserts the property by hand.
void amc::gen_cheapcopy() {
    amc::_db.c_u64 = amc::ind_ctype_Find("u64");
    amc::zs_sig_visit_RemoveAll();
    ind_beg(amc::_db_ctype_curs,ctype,amc::_db) {
        DeclareSize(ctype);
        ctype.cheap_copy = ctype.plaindata
            && ctype.declared_size > 0
            && ctype.declared_size <= MaxCheapCopySize;
    }ind_end;
}

// -----------------------------------------------------------------------------

// Alignment of the member LINE declares; 0 when its type is unknown here, -1 when LINE declares
// no member.
static int MemberAlignment(strptr line) {
    int ret = -1;
    strptr decl = StripComment(line);
    amc::MemberDecl member;
    if (VardeclQ(decl) && ParseMember(decl, member)) {
        // a type being sized now contains itself; ComputeCtypeSize reports that, once
        if (member.ftype && !member.ftype->in_compute_size) {
            ComputeCtypeSize(member.ftype);
        }
        ret = member.aligntype ? member.aligntype->alignment : member.ftype ? member.ftype->alignment : 0;
    }
    return ret;
}

// Append to OUT the lines of LINKS whose alignment lies in [LO,HI], the larger alignment first and
// otherwise in the order they came.
static void EmitLinks(cstring &out, strptr links, int lo, int hi) {
    for (int align = hi; align >= lo; align--) {
        ind_beg(Line_curs,line,links) {
            if (ch_N(line) && i32_Max(MemberAlignment(line), 0) == align) {
                out << line << eol;
            }
        }ind_end;
    }
}

// Place CTYPE's link block (the members that fields of other ctypes added, amc::InsVar) among its
// own members: each link member goes before the first own member whose alignment is at most its
// own, so 8-byte links lead and a 4-byte piece (a hash value, a heap index) lands where the own
// members drop to 4 bytes or less.  The own members keep the order of their field rows, which
// amc -fixpad sorts by alignment, so the struct packs with padding only at its end.
void amc::MergeLinkBody(amc::FCtype &ctype) {
    if (ch_N(ctype.body_link)) {
        cstring out;
        int pending = int(MaxAlignment);// largest alignment among the link members not yet placed
        int ncurly = 0;
        ind_beg(Line_curs,line,ctype.body) {
            int align = ncurly ? -1 : MemberAlignment(line);
            if (align >= 0 && pending >= align) {
                EmitLinks(out, ctype.body_link, i32_Max(align,1), pending);
                pending = i32_Max(align,1) - 1;
            }
            out << line << eol;
            ncurly = CountCurly(StripComment(line), ncurly);
        }ind_end;
        EmitLinks(out, ctype.body_link, 0, pending);
        ctype.body = out;
        ch_RemoveAll(ctype.body_link);
    }
}

static int ComputeCtypeSize(amc::FCtype *ctype) {
    if (bool_Update(ctype->size_locked,true)) {
        ctype->in_compute_size = true;
        if (ctype->c_csize) {
            ctype->totsize_byte = ctype->c_csize->size;
            ctype->alignment = ctype->c_csize->alignment;
        } else if (ctype->c_cextern) {
            ctype->size_unknown = true;
        } else {
            amc::MergeLinkBody(*ctype);
            int ncurly=0;
            ind_beg(Line_curs,line,ctype->body) {
                line=StripComment(line);
                ncurly=CountCurly(line,ncurly);// avoid inline functions
                if (VardeclQ(line) && !ncurly) {
                    ParseStructField(*ctype,line);
                }
            }ind_end;
            // insert padding at the end
            PadToAlignment(*ctype,ctype->alignment);
        }
        ctype->in_compute_size = false;
    } else if (ctype->in_compute_size) {
        // Re-entry while this ctype is being walked means it contains itself by value, so no finite
        // size exists.  Mark it unknown; CountStructField reports size_unknown_recursive per edge.
        ctype->size_unknown = true;
        prerr("amc.size_cycle"
              << Keyval("ctype",ctype->ctype)
              << Keyval("comment","ctype contains itself by value; size cannot be computed"));
        algo_lib::_db.exit_code=1;
    }
    return ctype->totsize_byte;
}

// -----------------------------------------------------------------------------

// Bit width of a ctype's storage: builtins carry an explicit csize, other types a
// computed totsize_byte.  Return 0 when the size is unknown in this run: neither value
// is set, or the computation failed (size_unknown), when totsize_byte holds only a
// partial sum and is not a width.  The result is i64 because the size cap
// (NarrowSize) and the uncapped csize.size permit byte sizes whose bit count exceeds
// i32, and a wrapped width would misfire every >0-gated width check.
i64 amc::Ctype_Nbit(amc::FCtype &ctype) {
    i64 size = ctype.c_csize ? i64(ctype.c_csize->size) : ctype.totsize_byte;
    return ctype.size_unknown ? 0 : 8*size;
}

// -----------------------------------------------------------------------------

// Recursively compute the sizes of all ctypes by scanning the generated struct of each,
// and generate a per-namespace SizeCheck function asserting that amc's sizes equal
// gcc's.
void amc::gen_compute_size() {
    ind_beg(amc::_db_csize_curs,csize,amc::_db) {
        if (csize.size == 0 || csize.alignment == 0 || csize.size % csize.alignment != 0) {
            prerr("amc.invalid_size"
                  <<Keyval("csize",csize.ctype)
                  <<Keyval("size",csize.size)
                  <<Keyval("alignment",csize.alignment)
                  <<Keyval("comment","Both size and alignment must be >0, and size must be a multiple of alignment"));
            algo_lib::_db.exit_code=1;
        } else if (!algo::u32_Pow2Q(csize.alignment) || csize.alignment > MaxAlignment) {
            // RoundUp's mask ~(alignment-1) is correct only for a power of two, and NarrowSize's
            // headroom covers size+alignment-1 only up to MaxAlignment
            prerr("amc.invalid_size"
                  <<Keyval("csize",csize.ctype)
                  <<Keyval("size",csize.size)
                  <<Keyval("alignment",csize.alignment)
                  <<Keyval("comment","alignment must be a power of 2, at most 16; a larger alignment needs wider NarrowSize headroom"));
            algo_lib::_db.exit_code=1;
        }
    }ind_end;
    ind_beg(amc::_db_ns_curs, ns, amc::_db) if (ns.select && ns.ns != "") {
        amc::FFunc *check = &amc::ind_func_GetOrCreate(tempstr() << ns.ns << "...SizeCheck");
        check->ret = "void";
        check->inl = true;// makes it immune to the 'unused' warning
        check->proto = "SizeCheck()";
        check->priv = true;
        ind_beg(amc::ns_c_ctype_curs, ctype, ns) {
            if (ctype.original) {
                if (ComputeCtypeSize(&ctype)!=-1 && ctype.totsize_byte>0 && !ctype.size_unknown) {
                    gendb::Ctypelen ctypelen;
                    ctypelen.ctype = ctype.ctype;
                    ctypelen.len = ctype.totsize_byte;
                    ctypelen.alignment = ctype.alignment;
                    ctypelen.padbytes = ctype.n_padbytes;
                    ctypelen.plaindata = ctype.plaindata;// save this, useful
                    amc::ctypelen_InsertMaybe(ctypelen);// create it
                    // a projected layout states these offsets to Go, Python and Rust, so the C++ build
                    // holds the struct to them whatever its namespace packs
                    bool layout = amc::ProjWireLangQ(ctype) && amc::ProjLayoutQ(ctype);
                    if ((ctype.p_ns->c_nsx && ctype.p_ns->c_nsx->pack) || layout) {
                        check->body << ctype.sizecheck;
                        check->body << "    algo_assert(sizeof("<<ctype.cpp_type<<") == "<<ctype.totsize_byte<<");\n";
                        Refurbish(ctype.sizecheck);
                    }
                }
            }
        }ind_end;
    }ind_end;
    // A bitfield wider than its accessor arg truncates on read.  Skip an arg of unknown size; read
    // signedness from the resolved type, since a wrapper ctype has no bltin row.
    ind_beg(amc::_db_field_curs, field, amc::_db) {
        if (field.c_bitfld) {
            amc::FCtype &argtype = *field.p_arg;
            amc::FCtype &argbase = *amc::StripWrappers(argtype, &argtype);
            i64 argbits = Ctype_Nbit(argtype);
            bool issigned = argbase.c_bltin && argbase.c_bltin->issigned;
            if (argbits > 0 && field.c_bitfld->width > argbits) {
                prerr("amc.bitfield_width_type"
                      <<Keyval("field",field.field)
                      <<Keyval("width",field.c_bitfld->width)
                      <<Keyval("argbits",argbits)
                      <<Keyval("comment","bitfield is wider than its arg type and would truncate on read; widen arg"));
                algo_lib::_db.exit_code++;
            } else if (argbits > 0 && issigned && field.c_bitfld->width < argbits) {
                prerr("amc.bitfield_signed_narrow"
                      <<Keyval("field",field.field)
                      <<Keyval("width",field.c_bitfld->width)
                      <<Keyval("argbits",argbits)
                      <<Keyval("comment","signed bitfield narrower than its arg type does not sign-extend on read; use an unsigned arg or make width span the full arg type"));
                algo_lib::_db.exit_code++;
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Generate the symbol for the size of CTYPE.  SizeEnums exist only for occasional
// ctypes, to avoid circular dependencies in headers.
tempstr amc::SizeEnum(amc::FCtype &ctype) {
    tempstr ret;
    ret << "sizeof_" << ctype.ctype;
    Translate(ret,".","_");
    return ret;
}

// -----------------------------------------------------------------------------

// Generate compile-time constants for the sizes of certain ctypes accessed from
// namespace NS, without including their headers.
void amc::gen_ns_size_enums() {
    amc::FNs &ns=*amc::_db.c_ns;
    tempstr str;
    algo::ListSep ls(", ");
    ind_beg(amc::ns_c_ctype_curs,ctype,ns) {
        ind_beg(amc::ctype_c_field_curs,field,ctype) {
            field.p_arg->enum_visited=false;
        }ind_end;
    }ind_end;
    ind_beg(amc::ns_c_ctype_curs,ctype,ns) {
        ind_beg(amc::ctype_c_field_curs,field,ctype) {
            if (field.reftype == dmmeta_Reftype_reftype_Opt && bool_Update(field.p_arg->enum_visited, true)) {
                if (field.p_arg->c_ctypelen) {
                    str << "    " << ls << SizeEnum(*field.p_arg) << " = " << field.p_arg->c_ctypelen->len << eol;
                } else {
                    // code won't compile if we can't use the sizeenum
                    prerr("amc.nolength"
                          <<Keyval("field",field.field)
                          <<Keyval("arg",field.arg)
                          <<Keyval("comment","Ctypelen must be enabled for this type"));
                    algo_lib::_db.exit_code=1;
                }
            }
        }ind_end;
    }ind_end;
    if (ch_N(str)) {
        BeginNsBlock(*ns.hdr, ns, "");
        *ns.hdr << ""<<eol;
        *ns.hdr << "// sizes types appearing as Opt or Varlen; these need to be here"<<eol;
        *ns.hdr << "// to allow inline implementations of _Get functions and avoid"<<eol;
        *ns.hdr << "// a circular dependency between headers"<<eol;
        *ns.hdr << "enum {" << eol;
        *ns.hdr << str;
        *ns.hdr << "};" << eol;
        EndNsBlock(*ns.hdr, ns, "");
    }
}

// -----------------------------------------------------------------------------

// Lay the member lines LINES out from offset 0 the way ComputeCtypeSize places a struct's
// members: SIZE is where the last member ends (no tail padding), ALIGN the largest alignment.
static void GroupLayout(strptr lines, i64 &size, int &align) {
    size = 0;
    align = 0;
    int ncurly = 0;
    ind_beg(Line_curs,line,lines) {
        strptr decl = StripComment(line);
        ncurly = CountCurly(decl,ncurly);
        amc::MemberDecl member;
        if (VardeclQ(decl) && !ncurly && ParseMember(decl, member) && member.ftype) {
            ComputeCtypeSize(member.ftype);
            int a = i32_Max(member.aligntype ? member.aligntype->alignment : member.ftype->alignment, 1);
            size = RoundUp(size,a) + i64(member.ftype->totsize_byte) * member.multiple;
            align = i32_Max(align,a);
        }
    }ind_end;
}

// True when amc -fixpad may reorder CTYPE's field rows: an in-memory record (F and a capital,
// FReq) whose layout nothing outside this process and no other ctype's layout fixes, and
// whose field order no generated function reads.  A ctype keeps its row order when a comparison
// or hash over its fields (ccmp, chash), a FAST or command-line codec, a string type (cstr), an
// ssimfile, a message header (typefld, lenfld, msgtype), pack, csize, cextern, a
// language projection, a JSON, protobuf or Kafka codec, a varlen tail or an asserted field
// offset (fldoffset) reads it; when another ctype uses it as a Base, or a ctype that is no
// in-memory record holds it by value; or when it has a Base that Castbase overlays.
static bool FixpadQ(amc::FCtype &ctype) {
    strptr name = name_Get(ctype);
    bool ret = ctype.original && ctype.p_ns->select && name.n_elems > 1 && name[0] == 'F' && algo_lib::UpperCharQ(name[1])
        && !ctype.c_ccmp && !ctype.c_chash && !ctype.c_cfast && !ctype.c_ccmdline && !ctype.c_cstr
        && !ctype.c_ssimfile && !ctype.c_pack && !ctype.c_typefld && !ctype.c_lenfld && !ctype.c_msgtype
        && !ctype.c_cextern && !ctype.c_csize && !ctype.c_bltin && amc::c_lang_N(ctype) == 0
        && !ctype.c_cjson && !ctype.c_cpbuf && !ctype.c_ckafka && amc::zd_varlenfld_EmptyQ(ctype);
    ind_beg(amc::ctype_c_field_curs, field, ctype) {
        ret = ret && !field.c_fldoffset
            && !(field.reftype == dmmeta_Reftype_reftype_Base && ctype.n_xref == 0);
    }ind_end;
    ind_beg(amc::ctype_zd_access_curs, access, ctype) {
        ret = ret && access.reftype != dmmeta_Reftype_reftype_Base
            && !(access.p_reftype->isval && !StartsWithQ(name_Get(*access.p_ctype),"F"));
    }ind_end;
    return ret;
}

// Print CTYPE's field rows in the order that packs its struct, when it differs from the rows'
// order.  A row's group is the members it adds (FField.member) plus those of the fields amc
// placed right after it (a Base copy, a hook's context: rowid with a fraction); a Bitfld row
// rides right after its source field, since Init sets its default into the source field after
// the source field's own init; another row with no members rides with the row before it.  The first row stays first, since it is the
// ctype's primary key and a Base must lead.  A row with a Userinit closes a segment: Init calls the
// Userinit at its row, after the rows before it and before the rows after it, and the Userinit may
// set those fields (algo_lib.FDb._db), so no row crosses it and it stays last in its segment.
// Within a segment the groups sort by alignment, larger first; within one alignment a group whose
// size is not a multiple of it goes last, so a smaller member fills its gap; otherwise the rows
// keep their order.  Each row prints as its key and acr.rowid, which acr -merge takes as the new
// place of the row.
static void FixpadCtype(amc::FCtype &ctype) {
    amc::c_fixpad_RemoveAll();
    u64 index = 0;
    u64 key = 0;
    u64 segment = 0;// rows with a Userinit passed so far
    amc::FField *row = NULL;// the row whose group is being collected
    tempstr lines;
    bool changed = false;
    for (int i = 0; i <= amc::c_field_N(ctype); i++) {
        amc::FField *field = i < amc::c_field_N(ctype) ? amc::c_field_Find(ctype,i) : NULL;
        bool child = field && !field->ssimrow && field->rowid != double(i64(field->rowid));
        if (field && child) {
            lines << field->member;
        }
        if (!field || field->ssimrow) {
            // the group of ROW is complete: give it its key, and a row with no members takes the key
            // of the row before it
            if (row) {
                i64 size = 0;
                int align = 0;
                GroupLayout(lines, size, align);
                if (align > 0) {
                    bool odd = size % align != 0;
                    key = (u64(MaxAlignment - align) << 48) | (u64(odd) << 40);
                }
                verblog("amc.fixpad_group"
                        << Keyval("field",row->field)
                        << Keyval("align",align)
                        << Keyval("size",size));
                // the first row is the ctype's key (and a Base must lead), so it stays first; the top 8
                // bits are the segment, and the low 8 bits order a source field's Bitfld rows after it
                bool userinit = amc::FindFfunc(*row, amc::amcdb_cbtype_Userinit) != NULL;
                u64 rowkey = userinit ? u64(0xFF) << 48 : key;
                row->fixpad_key = index == 0 ? 0 : (segment << 56) | rowkey | (index << 8);
                segment += userinit;
                index++;
                amc::c_fixpad_Insert(*row);
            }
            row = field;
            ch_RemoveAll(lines);
            if (field) {
                lines << field->member;
            }
        }
    }
    ind_beg(amc::_db_c_fixpad_curs, field, amc::_db) if (field.c_bitfld) {
        field.fixpad_key = field.c_bitfld->p_srcfield->fixpad_key + 1 + field.c_bitfld->offset;
    }ind_end;
    amc::c_fixpad_QuickSort();
    double prev = 0;
    ind_beg(amc::_db_c_fixpad_curs, field, amc::_db) {
        changed = changed || (ind_curs(field).index > 0 && field.rowid < prev);
        prev = field.rowid;
    }ind_end;
    if (changed) {
        ind_beg(amc::_db_c_fixpad_curs, field, amc::_db) {
            prlog("dmmeta.field  field:" << field.field << "  acr.rowid:" << ind_curs(field).index);
        }ind_end;
    }
    amc::c_fixpad_RemoveAll();
}

// With amc -fixpad: print the field rows of each in-memory ctype whose rows can move (FixpadQ)
// in the order that packs its struct (FixpadCtype), for acr -merge -write.  Main_Gen ends the run
// after this step, so amc writes no source.
void amc::gen_fixpad() {
    if (amc::_db.cmdline.fixpad) {
        ind_beg(amc::_db_ctype_curs, ctype, amc::_db) if (FixpadQ(ctype)) {
            FixpadCtype(ctype);
        }ind_end;
    }
}
