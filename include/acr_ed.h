// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2024 Astra
// Copyright (C) 2023-2024 AlgoRND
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
// Target: acr_ed (exe) -- Script generator for common dev tasks
// Exceptions: yes
// Header: include/acr_ed.h
//

#include "include/algo.h"
#include "include/gen/acr_ed_gen.h"
#include "include/gen/acr_ed_gen.inl.h"

namespace acr_ed { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/acr_ed/ctype.cpp -- Create, delete, rename ctype
    //

    // Pick a default reftype for a subset: Pkey if the target type is relational,
    // otherwise Val.
    dmmeta::ReftypePkey SubsetPickReftype(algo::strptr ctype_key);

    // Structured pkey creation, triggered with -subset X -subset2 Y -separator Z.  Create
    // two fields under CTYPE, one referring to ctype cmdline.subset and one to
    // cmdline.subset2, as substrings of FIELD_PKEY.
    void CreateCrossProduct(dmmeta::Ctype &ctype, dmmeta::Field &field_pkey);

    // Return max+1 of the msgtypes value (an integer) whose msgtypes first field is Base
    // and whose arg is TARGET_SUBSET.
    // ignore:bigret
    cstring getNextMsgTypeValue(strptr target_subset);

    // Create a new ctype, either relational (a subset of the cross product of two other
    // types) or in-memory.
    // acr_ed -create -ctype acmdb.Devos -subset1 acmdb.Device -subset2 acmdb.Os -separator /
    // acr_ed -create -ctype atf_tmsg.FOrder -reftype Tpool -indexed
    //     (user-implemented function, prototype is in amc-generated header)
    // void edaction_Create_Ctype(); // dev.edaction:Create_Ctype

    // acr_ed -ctype:X -del -write
    // void edaction_Delete_Ctype(); // dev.edaction:Delete_Ctype

    // acr_ed -ctype:X -rename:Y -write
    // void edaction_Rename_Ctype(); // dev.edaction:Rename_Ctype

    // -------------------------------------------------------------------
    // cpp/acr_ed/field.cpp -- Create, delete, rename field
    //

    // Delete a field from the schema, and rewrite every ssimfile whose rows carry its
    // values, through the ctype's Base chain.  Dropping the schema row alone leaves the values in the ssimfile, because acr
    // ignores an attribute that its ctype does not recognize, so acr -check, amc and a
    // query of the row never see them.  Reading a row through the new schema and writing
    // it back drops the attribute, so rewrite each ssimfile that holds rows of the edited
    // ctype once the schema row is gone.
    //     (user-implemented function, prototype is in amc-generated header)
    // void edaction_Delete_Field(); // dev.edaction:Delete_Field

    // Rename a field within its ctype, and refuse the spellings of -rename that cannot
    // mean what they look like.
    //
    // A bare new name is the ordinary form: `acr_ed -field a.B.c -rename d` renames the
    // field to a.B.d.  The full pkey a.B.d means the same, because a rename keeps the
    // ctype.  `-rename field:a.B.d` is the query spelling: `acr` reads `field:a.B` as the
    // ctype and writes a record whose pkey no query finds, so refuse the prefix.
    //
    // A new name with a different ctype moves the field to another table.  `acr` renames
    // the column of the ctype in the *new* pkey, so where the old ctype has an ssimfile
    // its rows keep an attribute no field claims, invisible to `acr -check`, `amc` and a
    // query of the row.  Refuse the move whenever either side is ssim-backed, and do a
    // delete and a create instead.  Between two in-memory ctypes no column is stranded,
    // so the move goes through.
    //
    // The script is one acr command: acr renames the column itself (ScheduleCascadeUpdate)
    // in the ssimfile of the field's ctype alone, where Delete_Field walks the Base chain.
    // amc renames the struct member with no alias, so the caller fixes hand-written C++.
    // Comptest acr_ed.RenameField holds the outcomes.
    // void edaction_Rename_Field(); // dev.edaction:Rename_Field
    // void edaction_Create_Field(); // dev.edaction:Create_Field

    // Create the records that the reftype acr_ed::_db.cmdline.reftype requires for FIELD:
    // Ptrary -> dmmeta.ptrary, Llist -> dmmeta.llist, Tary -> dmmeta.tary,
    // Bheap -> dmmeta.bheap, Thash -> dmmeta.thash, Inlary -> dmmeta.inlary.
    // ARG is the field's arg type, and REFTYPE its reftype.
    void InsertFieldExtras(strptr field, algo::strptr arg, strptr reftype);

    // Make FIELD indexed by a hash, the same as creating an FDb.ind_<name>.
    void CreateHashIndex(dmmeta::Field &field);

    // -------------------------------------------------------------------
    // cpp/acr_ed/finput.cpp
    //

    // #AL# todo: merge this with -create -ctype
    //     (user-implemented function, prototype is in amc-generated header)
    // void edaction_Create_Finput(); // dev.edaction:Create_Finput

    // Give the Hook field named by -field one function per row of its table, by writing
    // its dmmeta.gfunc row, and create the field as a Hook if it does not exist.  The table
    // must be gstatic; acr_ed refuses before writing.
    // void edaction_Create_Gfunc(); // dev.edaction:Create_Gfunc

    // -------------------------------------------------------------------
    // cpp/acr_ed/key.cpp -- Create a row of any table, and the functions it asks for
    //

    // Add the row that -key describes, run amc, and stub out the user functions that amc
    // declares for the row.  -key is a tuple: its first attribute names the table and the
    // row's key (unittest:algo_lib.Widget), and every other attribute goes on the row
    // ('fstep:ns.FDb.zd_x steptype:InlineRecur').  -comment sets the comment; an omitted
    // attribute takes its default; -e opens the stubs.  Refuse a missing table, an
    // existing row, or an attribute that names no field of the table.
    //     (user-implemented function, prototype is in amc-generated header)
    // void edaction_Create_Key(); // dev.edaction:Create_Key

    // -------------------------------------------------------------------
    // cpp/acr_ed/main.cpp
    //

    // Request that amc runs after the current script
    void NeedAmc();
    void RegisterFile(algo::strptr fname, algo::strptr comment);

    // Retrieve BASE type for CTYPE
    acr_ed::FCtype *Basetype(acr_ed::FCtype &ctype);

    // Retrieve the pkey field of ctype CTYPE, or throw if CTYPE has no fields.
    acr_ed::FField *PkeyField(algo::strptr pkey);

    // Convert string to lower_under format: SomeString -> some_String
    tempstr ToLowerUnder(strptr str);

    // Convert string to CamelCase format: some_string -> SomeString
    tempstr ToCamelCase(strptr str);
    void InsertSrcfileInclude(algo_lib::Replscope &R, bool mainheader);
    void ScriptEditFile(algo_lib::Replscope &R, strptr fname);

    // Run the one selected dev.edaction, and refuse zero or several selected actions, with
    // the table of actions.  A new action is a dev.edaction row with needamc and a one-line
    // usage comment, a case in the matching Select* function, and its edaction_ handler.
    void ProcessAction();
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:acr_ed

    // -------------------------------------------------------------------
    // cpp/acr_ed/srcfile.cpp -- Create, delete, rename source file
    //

    // Create cpp, script, h or readme file
    //     (user-implemented function, prototype is in amc-generated header)
    // void edaction_Create_Srcfile(); // dev.edaction:Create_Srcfile

    // Rename cpp, h, or readme file.
    // The file stays in the target that lists it, unless -target names another one.
    // A file that no target lists gets no targsrc.
    // void edaction_Rename_Srcfile(); // dev.edaction:Rename_Srcfile

    // Delete cpp,h, or readme file
    // void edaction_Delete_Srcfile(); // dev.edaction:Delete_Srcfile

    // -------------------------------------------------------------------
    // cpp/acr_ed/ssimfile.cpp -- Create, delete, rename ssim file
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void edaction_Create_Ssimfile(); // dev.edaction:Create_Ssimfile

    // Rename an ssimfile in order: the key field named after it, which renames the rows'
    // attribute; the ssimfile with -g -x, which moves the file under git; then the ctype
    // when its name follows the ssimfile's.  A bare acr -rename of the ssimfile does the
    // second step alone and leaves the attribute name and the file path.
    // void edaction_Rename_Ssimfile(); // dev.edaction:Rename_Ssimfile
    // void edaction_Delete_Ssimfile(); // dev.edaction:Delete_Ssimfile

    // -------------------------------------------------------------------
    // cpp/acr_ed/target.cpp -- Create, delete, rename target
    //
    //     (user-implemented function, prototype is in amc-generated header)
    // void edaction_Create_Target(); // dev.edaction:Create_Target
    // void edaction_Rename_Target(); // dev.edaction:Rename_Target
    // void edaction_Delete_Target(); // dev.edaction:Delete_Target
}
