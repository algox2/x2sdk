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
// Target: lib_prot (lib) -- Library covering all protocols
// Exceptions: NO
// Source: cpp/lib_prot/protoset.cpp
//
// A protoset payload schema is a serialized FileDescriptorSet, which the generated codec of
// pbdesc reads and writes.  PbmsgProtoset writes a stated message and every message it reaches;
// ProtosetPbmsg states the messages a named message reaches, under a scope, so two sets that
// define one message name apart keep apart.  A bytes field whose JSON form is hex carries the
// x2 field option pbdesc.FieldOptions.hex.

#include "include/algo.h"
#include "include/lib_pb.h"
#include "include/lib_prot.h"
#include "include/gen/pbdesc_gen.h"
#include "include/gen/pbdesc_gen.inl.h"

// The row of amcdb.pbtype whose descriptor.proto number is TYPE; NULL for group or a number
// past the table.
static lib_pb::FPbtype *DescType(i32 type) {
    lib_pb::FPbtype *ret = NULL;
    ind_beg(lib_pb::_db_pbtype_curs, row, lib_pb::_db) if (row.descnum == type) {
        ret = &row;
    }ind_end;
    return ret;
}

// Return NAME without its scope, the text up to and including its first ':'.
static strptr Unscoped(strptr name) {
    int colon = algo::FindChar(name, ':');
    return colon >= 0 ? algo::RestFrom(name, colon + 1) : name;
}

// Return the scope of NAME with its ':', empty for a name without one.
static strptr ScopeOf(strptr name) {
    int colon = algo::FindChar(name, ':');
    return algo::FirstN(name, colon + 1);
}

// Return the JSON key of FIELD: its json_name, else its camelCase name.
static tempstr FieldJson(pbdesc::FieldDescriptorProto &field) {
    return ch_N(field.json_name) > 0 ? tempstr() << field.json_name : lib_pb::ToJsonName(field.name);
}

// Empty the scratch tables of a read or a write.
static void ClearScratch() {
    lib_prot::c_reach_RemoveAll();
    lib_prot::protofld_RemoveAll();
    lib_prot::protomsg_RemoveAll();
}

// -----------------------------------------------------------------------------

// Append to OUT the FieldDescriptorProto of KEY.  An enum writes as int32, its wire and JSON
// form, since the stated messages hold no enum values.
static void PutField(pbdesc::DescriptorProto &out, lib_pb::FPbkey &key) {
    u8 type = key.p_pbtype->descnum;
    bool scalar = key.p_pbtype->wire_type != 2;
    pbdesc::FieldDescriptorProto &field = pbdesc::field_Alloc(out);
    pbdesc::name_Set(field, key.name);
    pbdesc::number_Set(field, key.number);
    pbdesc::label_Set(field, key.rep ? 3 : 1);
    pbdesc::type_Set(field, type == amcdb_Pbtype_descnum_enum ? i32(amcdb_Pbtype_descnum_int32) : i32(type));
    if (key.p_msg) {
        pbdesc::type_name_Set(field, tempstr() << "." << Unscoped(key.p_msg->pbmsg));
    }
    if (key.rep && scalar) {
        pbdesc::options_SetPresent(field);
        pbdesc::packed_Set(field.options, key.packed);
    }
    if (key.hex) {
        pbdesc::options_SetPresent(field);
        pbdesc::hex_Set(field.options, true);
    }
    if (key.oneof_bit != 0) {
        pbdesc::oneof_index_Set(field, i32(algo::u64_BitScanForward(key.oneof_bit)));
    }
    pbdesc::json_name_Set(field, key.pbkey);
}

// Fill OUT with the DescriptorProto of MSG, a message the write holds, and the messages nested in it.
// cpp.recursion: the depth is the nesting of stated names, which ProtosetPbmsg bounds by the decode's.
static void PutMessage(pbdesc::DescriptorProto &out, lib_prot::FProtomsg &msg) {
    lib_pb::FPbmsg &pbmsg = *msg.p_pbmsg;
    u64 bits = 0;
    pbdesc::name_Set(out, algo::Pathcomp(Unscoped(pbmsg.pbmsg), ".RR"));
    ind_beg(lib_pb::pbmsg_c_pbkey_curs, key, pbmsg) {
        PutField(out, key);
        bits |= key.oneof_bit;
    }ind_end;
    // a oneof's index in the declarations is the position of its bit, which PbkeyOneof gives out in order
    for (u64 bit = 1; bit != 0 && (bits & bit) != 0; bit <<= 1) {
        pbdesc::OneofDescriptorProto &decl = pbdesc::oneof_decl_Alloc(out);
        ind_beg(lib_pb::pbmsg_c_pbkey_curs, key, pbmsg) if (key.oneof_bit == bit && !pbdesc::name_PresentQ(decl)) {
            pbdesc::name_Set(decl, key.oneof);
        }ind_end;
    }
    // a singular field the encoder writes at zero is a proto3 optional, whose synthetic oneof follows the real ones
    int i = 0;
    ind_beg(lib_pb::pbmsg_c_pbkey_curs, key, pbmsg) {
        pbdesc::FieldDescriptorProto &field = pbdesc::field_qFind(out, i);
        if (key.present && !key.rep && key.oneof_bit == 0) {
            pbdesc::proto3_optional_Set(field, true);
            pbdesc::oneof_index_Set(field, pbdesc::oneof_decl_N(out));
            pbdesc::name_Set(pbdesc::oneof_decl_Alloc(out), tempstr() << "_" << key.name);
        }
        i++;
    }ind_end;
    ind_beg(lib_prot::protomsg_c_nested_curs, nested, msg) {
        PutMessage(pbdesc::nested_type_Alloc(out), nested);
    }ind_end;
}

// Hold the stated message PBMSG in the write (FDb.c_reach), once.
static void HoldMessage(lib_pb::FPbmsg &pbmsg) {
    if (!lib_prot::ind_protomsg_Find(pbmsg.pbmsg)) {
        lib_prot::FProtomsg &msg = lib_prot::protomsg_Alloc();
        msg.protomsg = pbmsg.pbmsg;
        msg.p_pbmsg = &pbmsg;
        vrfy_(lib_prot::protomsg_XrefMaybe(msg));
        lib_prot::c_reach_Insert(msg);
    }
}

// Replace OUT with the FileDescriptorSet of MSG and every message it reaches: one proto3 file
// whose package is the longest prefix of MSG's name that names no stated message.  A message
// nests in the message its name continues, which the write holds too.  A reached message of
// another package is a named error, since the file holds one package.
void lib_prot::PbmsgProtoset(lib_pb::FPbmsg &msg, algo::ByteAry &out) {
    strptr scope(ScopeOf(msg.pbmsg));
    tempstr package(algo::Pathcomp(Unscoped(msg.pbmsg), ".RL"));
    while (ch_N(package) > 0 && lib_pb::ind_pbmsg_Find(tempstr() << scope << package)) {
        package = algo::Pathcomp(package, ".RL");
    }
    ClearScratch();
    HoldMessage(msg);
    tempstr other;
    // each pass holds the messages the fields of one held message hold, and the message it nests in
    for (int i = 0; i < lib_prot::c_reach_N(); i++) {
        lib_prot::FProtomsg &held = *lib_prot::c_reach_Find(i);
        ind_beg(lib_pb::pbmsg_c_pbkey_curs, key, *held.p_pbmsg) if (key.p_msg) {
            HoldMessage(*key.p_msg);
        }ind_end;
        strptr parent(algo::Pathcomp(Unscoped(held.protomsg), ".RL"));
        lib_pb::FPbmsg *outer = parent == package ? NULL : lib_pb::ind_pbmsg_Find(tempstr() << scope << parent);
        if (outer) {
            held.parent = outer->pbmsg;
            HoldMessage(*outer);
        } else if (parent != package && ch_N(other) == 0) {
            other << held.protomsg;
        }
    }
    pbdesc::FileDescriptorSet set;
    pbdesc::FileDescriptorProto &file = pbdesc::file_Alloc(set);
    pbdesc::name_Set(file, tempstr() << package << ".proto");
    pbdesc::package_Set(file, package);
    pbdesc::syntax_Set(file, "proto3");
    ind_beg(lib_prot::_db_c_reach_curs, held, lib_prot::_db) {
        lib_prot::FProtomsg *outer = lib_prot::ind_protomsg_Find(held.parent);
        if (outer) {
            lib_prot::c_nested_Insert(*outer, held);
        }
    }ind_end;
    ind_beg(lib_prot::_db_c_reach_curs, held, lib_prot::_db) if (ch_N(held.parent) == 0) {
        PutMessage(pbdesc::message_type_Alloc(file), held);
    }ind_end;
    ClearScratch();
    vrfy(ch_N(other) == 0, tempstr() << "lib_prot.protoset_package" << Keyval("message", other)
         << Keyval("package", package) << Keyval("comment", "a protoset of stated messages holds one package"));
    ary_RemoveAll(out);
    pbdesc::FileDescriptorSet_PbufEncode(out, set);
}

// -----------------------------------------------------------------------------

// Index DESC, a message of the set whose full name is NAME and whose file is PROTO3, and its nested
// types, by full name
// (FDb.ind_protomsg).  Set ERR, once, for a name the set defines twice.
// cpp.recursion: the decode bounds the nesting of the records it fills.
static void IndexMessage(pbdesc::DescriptorProto &desc, strptr name, bool proto3, algo::cstring &err) {
    lib_prot::FProtomsg &msg = lib_prot::protomsg_Alloc();
    msg.protomsg = name;
    msg.p_desc = &desc;
    msg.proto3 = proto3;
    if (!lib_prot::protomsg_XrefMaybe(msg)) {
        lib_prot::protomsg_RemoveLast();
        if (ch_N(err) == 0) {
            err << "lib_prot.protoset_twice" << Keyval("message", name) << Keyval("comment", "the set defines the message twice");
        }
    }
    ind_beg(pbdesc::DescriptorProto_nested_type_curs, nested, desc) {
        IndexMessage(nested, tempstr() << name << "." << nested.name, proto3, err);
    }ind_end;
}

// Return the tag of the check FIELD of DESC fails, empty when it passes: no name or a number
// outside 1..2^29-1, a type amcdb.pbtype lacks (group), a message TARGET the set does not hold, a
// oneof DESC does not declare or past the 64th, or the name, number or JSON key of a field checked
// before (FDb.protofld).
static tempstr FieldCheck(pbdesc::DescriptorProto &desc, pbdesc::FieldDescriptorProto &field, lib_prot::FProtomsg *target) {
    tempstr ret;
    if (ch_N(field.name) == 0 || field.number < 1 || field.number > 536870911) {
        ret << "protoset_field";
    } else if (!DescType(field.type)) {
        ret << "protoset_type";
    } else if (field.type == amcdb_Pbtype_descnum_message && !target) {
        ret << "protoset_typename";
    } else if (pbdesc::oneof_index_PresentQ(field) && (field.oneof_index < 0 || field.oneof_index >= pbdesc::oneof_decl_N(desc) || (!field.proto3_optional && field.oneof_index >= 64))) {
        ret << "protoset_oneof";
    } else if (lib_prot::ind_protofld_Find(field.name)) {
        ret << "protoset_name";
    } else if (lib_prot::ind_protonum_Find(u32(field.number))) {
        ret << "protoset_number";
    } else if (lib_prot::ind_protojson_Find(FieldJson(field))) {
        ret << "protoset_json";
    }
    return ret;
}

// Check the fields of MSG, a message the named message reaches (FieldCheck), and add the messages
// they hold to the walk (FDb.c_reach).  Set ERR, once, for the first field that fails.
static void CheckMessage(lib_prot::FProtomsg &msg, algo::cstring &err) {
    pbdesc::DescriptorProto &desc = *msg.p_desc;
    lib_prot::protofld_RemoveAll();
    ind_beg(pbdesc::DescriptorProto_field_curs, field, desc) if (ch_N(err) == 0) {
        lib_prot::FProtomsg *target = NULL;
        if (field.type == amcdb_Pbtype_descnum_message && algo::StartsWithQ(field.type_name, ".")) {
            target = lib_prot::ind_protomsg_Find(algo::RestFrom(strptr(field.type_name), 1));
        }
        tempstr why(FieldCheck(desc, field, target));
        if (ch_N(why) > 0) {
            err << "lib_prot." << why << Keyval("message", msg.protomsg) << Keyval("field", field.name)
                << Keyval("number", field.number) << Keyval("type", field.type) << Keyval("type_name", field.type_name)
                << Keyval("json", FieldJson(field));
        } else {
            lib_prot::FProtofld &fld = lib_prot::protofld_Alloc();
            fld.protofld = field.name;
            fld.json = FieldJson(field);
            fld.number = u32(field.number);
            vrfy_(lib_prot::protofld_XrefMaybe(fld));
            if (target) {
                lib_prot::c_reach_Insert(*target);
            }
        }
    }ind_end;
}

// State MSG, a message the named message reaches, and its fields under SCOPE.
static void StateMessage(lib_prot::FProtomsg &msg, strptr scope) {
    pbdesc::DescriptorProto &desc = *msg.p_desc;
    tempstr scoped(tempstr() << scope << ":" << msg.protomsg);
    // a message with no field is stated too: PbkeyAdd makes only the messages of the fields it adds
    lib_pb::ind_pbmsg_GetOrCreate(scoped);
    ind_beg(pbdesc::DescriptorProto_field_curs, field, desc) {
        bool rep = field.label == 3;
        bool message = field.type == amcdb_Pbtype_descnum_message;
        lib_pb::FPbtype &type = *DescType(field.type);
        bool unpacked = pbdesc::options_PresentQ(field) && pbdesc::packed_PresentQ(field.options) && !field.options.packed;
        tempstr key(tempstr() << scoped << "." << field.name);
        lib_pb::PbkeyAdd(key, field.number, type.pbtype, rep && type.wire_type != 2 && !unpacked, FieldJson(field));
        if (pbdesc::options_PresentQ(field) && field.options.hex) {
            lib_pb::PbkeyHex(key);
        }
        tempstr sub(message ? tempstr() << scope << ":" << algo::RestFrom(strptr(field.type_name), 1) : tempstr());
        lib_pb::PbkeySub(key, sub, rep);
        // a proto3 optional's oneof is synthetic: its one member is no oneof of the stated message
        if (pbdesc::oneof_index_PresentQ(field) && !field.proto3_optional) {
            lib_pb::PbkeyOneof(key, pbdesc::oneof_decl_qFind(desc, field.oneof_index).name);
        }
        // a field with presence writes its zero: a oneof member, a proto3 optional, any singular field of proto2
        if (!rep && (pbdesc::oneof_index_PresentQ(field) || field.proto3_optional || !msg.proto3)) {
            lib_pb::PbkeyPresent(key);
        }
    }ind_end;
}

// State the messages of the FileDescriptorSet SET that MSGNAME, a full name such as
// otlppb.Span, reaches, under SCOPE, each named <scope>:<full name>, and return MSGNAME's.
// Every check runs before the first statement, so a refused set states nothing: a set the
// decode refuses, a message defined twice, no MSGNAME, and a field FieldCheck refuses are each
// a named error that names the message and the field.  A scope holds one set (FDb.protoscope):
// the same bytes read again state only the messages not stated yet, and other bytes are a named error.
lib_pb::FPbmsg &lib_prot::ProtosetPbmsg(algo::memptr set, algo::strptr scope, algo::strptr msgname) {
    lib_prot::FProtoscope *known = lib_prot::ind_protoscope_Find(scope);
    vrfy(!known || algo::memptr_ToStrptr(ary_Getary(known->set)) == algo::memptr_ToStrptr(set), tempstr()
         << "lib_prot.protoset_scope" << Keyval("scope", scope) << Keyval("message", msgname)
         << Keyval("comment", "the scope holds another set: give each set its own scope"));
    tempstr scoped(tempstr() << scope << ":" << msgname);
    lib_pb::FPbmsg *ret = lib_pb::ind_pbmsg_Find(scoped);
    if (!ret) {
        tempstr err;
        pbdesc::FileDescriptorSet decoded;
        algo::memptr buf(set);
        if (!pbdesc::FileDescriptorSet_PbufDecode(buf, decoded)) {
            err << "lib_prot.protoset_decode" << Keyval("comment", "the set breaks the wire format or nests past the decode's bound");
        }
        ClearScratch();
        ind_beg(pbdesc::FileDescriptorSet_file_curs, file, decoded) {
            ind_beg(pbdesc::FileDescriptorProto_message_type_curs, desc, file) {
                IndexMessage(desc, tempstr() << file.package << (ch_N(file.package) > 0 ? "." : "") << desc.name, file.syntax == "proto3", err);
            }ind_end;
        }ind_end;
        lib_prot::FProtomsg *root = lib_prot::ind_protomsg_Find(msgname);
        if (!root && ch_N(err) == 0) {
            err << "lib_prot.protoset_nomsg" << Keyval("message", msgname) << Keyval("comment", "the set does not define the message");
        }
        if (root) {
            lib_prot::c_reach_Insert(*root);
        }
        // CheckMessage appends to c_reach the messages the fields hold
        for (int i = 0; i < lib_prot::c_reach_N() && ch_N(err) == 0; i++) {
            CheckMessage(*lib_prot::c_reach_Find(i), err);
        }
        if (ch_N(err) == 0) {
            ind_beg(lib_prot::_db_c_reach_curs, msg, lib_prot::_db) {
                StateMessage(msg, scope);
            }ind_end;
            ret = lib_pb::ind_pbmsg_Find(scoped);
            if (!known) {
                lib_prot::FProtoscope &held = lib_prot::protoscope_Alloc();
                held.protoscope = scope;
                ary_Setary(held.set, set);
                vrfy_(lib_prot::protoscope_XrefMaybe(held));
            }
        }
        ClearScratch();
        vrfy(ch_N(err) == 0, err);
    }
    return *ret;
}
