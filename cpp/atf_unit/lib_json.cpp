// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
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
// Source: cpp/atf_unit/lib_json.cpp
//

#include "include/atf_unit.h"
#include "include/lib_json.h"

// auxiliary function to invoke parser
// one by one char or whole buffer
static void InvokeParser(lib_json::FParser &parser, strptr buf, bool by_one_char) {
    u32 incr = by_one_char ? 1 : elems_N(buf);
    for (i32 i=0; i<elems_N(buf); i += incr) {
        JsonParse(parser,FirstN(RestFrom(buf,i),incr));
    }
    // always finalize
    JsonParse(parser,"");
}

void atf_unit::unittest_lib_json_Empty() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " \t \r \n" : "",by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node == NULL;
        TESTCMP(ok,true);
    }
}

void atf_unit::unittest_lib_json_TokenNull() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " \t \r \n null\n \t \r " : "null", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_null);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_TokenFalse() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " \t \r \n false\n \t \r " : "false", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_false);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_TokenTrue() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " \t \r \n true\n \t \r " : "true", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_true);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_SimpleNumber() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " \t \r \n 1\n \t \r " : "1", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_number);
            TESTCMP(parser.root_node->value,"1");
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_SimpleString() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " \t \r \n \"abc\"\n \t \r " : "\"abc\"", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_string);
            TESTCMP(parser.root_node->value,"abc");
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_EmptyArray() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " \t \r \n [ \n \t \r ]\n \t \r " : "[]", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_array);
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_Emptyobject() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " \t \r \n { \n \t \r }\n \t \r " : "{}", by_one_char);

        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_object);
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_SecString() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? "  \n \t \rthrow 'allowIllegalResourceCall is false.';   \n \t \r " : "throw 'allowIllegalResourceCall is false.';", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node == NULL;
        TESTCMP(ok,true);
    }
}

void atf_unit::unittest_lib_json_NumberZero() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? "  0  " :  "0" , by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_number);
            TESTCMP(parser.root_node->value,"0");
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_NumberManyDigits() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? "  1234567890  " :  "1234567890" , by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_number);
            TESTCMP(parser.root_node->value,"1234567890");
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_NumberDecimal() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? "  12345.67890  " :  "12345.67890" , by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_number);
            TESTCMP(parser.root_node->value,"12345.67890");
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_NumberExponent1() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? "  12345678E90  " :  "12345678E90" , by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_number);
            TESTCMP(parser.root_node->value,"12345678E90");
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_NumberExponent2() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? "  12345678e90  " :  "12345678e90" , by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_number);
            TESTCMP(parser.root_node->value,"12345678e90");
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_NumberCombined1() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " -12345.678E+90 " :  "-12345.678E+90" , by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_number);
            TESTCMP(parser.root_node->value,"-12345.678E+90");
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_NumberCombined2() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " 12345.678e-90 " :  "12345.678e-90" , by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_number);
            TESTCMP(parser.root_node->value,"12345.678e-90");
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_StringEmpty() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " \"\" " : "\"\"", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_string);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_StringWithEscapes() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " \"\\\\\\\"\\/\\b\\f\\n\\r\\t\\u0001\\u001f\\uD852\\udF62'\" " : "\"\\\\\\\"\\/\\b\\f\\n\\r\\t\\u0001\\u001f\\uD852\\udF62'\"", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_string);
            TESTCMP(parser.root_node->value,"\\\"/\b\f\n\r\t\x01\x1f\xf0\xa4\xad\xa2'"); // last letter is U+24B62 utf-8 four bytes
            TESTCMP(c_child_N(*parser.root_node),0);
        }
    }
}

void atf_unit::unittest_lib_json_ObjFieldTokenNull() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " { \"field\" : null } " : "{\"field\":null}", by_one_char);

        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 1 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_object);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_field);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"field");
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->type,lib_json_FNode_type_null);
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->value,"");
            TESTCMP(c_child_N(*c_child_Find(*c_child_Find(*parser.root_node,0),0)),0);
        }
    }
}

void atf_unit::unittest_lib_json_ObjFieldTokenFalse() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " { \"field\" : false }" : "{\"field\":false}", by_one_char);

        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 1 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_object);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_field);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"field");
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->type,lib_json_FNode_type_false);
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->value,"");
            TESTCMP(c_child_N(*c_child_Find(*c_child_Find(*parser.root_node,0),0)),0);
        }
    }
}

void atf_unit::unittest_lib_json_ObjFieldTokenTrue() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " { \"field\" : true }" : "{\"field\":true}", by_one_char);

        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 1 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_object);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_field);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"field");
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->type,lib_json_FNode_type_true);
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->value,"");
            TESTCMP(c_child_N(*c_child_Find(*c_child_Find(*parser.root_node,0),0)),0);
        }
    }
}

void atf_unit::unittest_lib_json_ObjFieldSimpleNumber() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " { \"field\" : 1 } " : "{\"field\":1}", by_one_char);

        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 1 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_object);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_field);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"field");
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->type,lib_json_FNode_type_number);
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->value,"1");
            TESTCMP(c_child_N(*c_child_Find(*c_child_Find(*parser.root_node,0),0)),0);
        }
    }
}

void atf_unit::unittest_lib_json_ObjFieldSimpleString() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " { \"field\" : \"abc\" } " : "{\"field\":\"abc\"}", by_one_char);

        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 1 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_object);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_field);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"field");
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->type,lib_json_FNode_type_string);
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->value,"abc");
            TESTCMP(c_child_N(*c_child_Find(*c_child_Find(*parser.root_node,0),0)),0);
        }
    }
}

void atf_unit::unittest_lib_json_ObjFieldEmptyArray() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " { \"field\" : [ ] } " : "{\"field\":[]}", by_one_char);

        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 1 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_object);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_field);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"field");
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->type,lib_json_FNode_type_array);
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->value,"");
            TESTCMP(c_child_N(*c_child_Find(*c_child_Find(*parser.root_node,0),0)),0);
        }
    }
}

void atf_unit::unittest_lib_json_ObjFieldEmptyObject() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " { \"field\" : { } } " : "{\"field\":{}}", by_one_char);

        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 1 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_object);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_field);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"field");
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->type,lib_json_FNode_type_object);
            TESTCMP(c_child_Find(*c_child_Find(*parser.root_node,0),0)->value,"");
            TESTCMP(c_child_N(*c_child_Find(*c_child_Find(*parser.root_node,0),0)),0);
        }
    }
}

void atf_unit::unittest_lib_json_ObjFieldAll() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser
                     , with_blanks ? " { \"field1\" : null , \"field2\" : false , \"field3\" : true , \"field4\" : 1 , \"field5\" : \"abc\" , \"field6\" : [ ] , \"field7\" : { } } "
                     : "{\"field1\":null,\"field2\":false,\"field3\":true,\"field4\":1,\"field5\":\"abc\",\"field6\":[],\"field7\":{}}"
                     , by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 7;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_object);
            TESTCMP(parser.root_node->value,"");
            frep_(i,7) {
                lib_json::FNode *field = c_child_Find(*parser.root_node,i);
                bool ok2 = c_child_N(*field) == 1;
                TESTCMP(ok2,true);
                if (ok2) {
                    TESTCMP(field->type,lib_json_FNode_type_field);
                    TESTCMP(field->value,tempstr()<<"field"<<(i+1));
                    u32 type;
                    const char *value;
                    switch (i) {
                    case 1:  type = lib_json_FNode_type_false  ; value = ""    ; break;
                    case 2:  type = lib_json_FNode_type_true   ; value = ""    ; break;
                    case 3:  type = lib_json_FNode_type_number ; value = "1"   ; break;
                    case 4:  type = lib_json_FNode_type_string ; value = "abc" ; break;
                    case 5:  type = lib_json_FNode_type_array  ; value = ""    ; break;
                    case 6:  type = lib_json_FNode_type_object ; value = ""    ; break;
                    default: type = lib_json_FNode_type_null   ; value = ""    ; // case 0
                    }
                    TESTCMP(c_child_Find(*field,0)->type,type);
                    TESTCMP(c_child_Find(*field,0)->value,value);
                    TESTCMP(c_child_N(*c_child_Find(*field,0)),0);
                }
            }
        }
    }
}

void atf_unit::unittest_lib_json_ArrayTokenNull() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " [ null ] " : "[null]", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 0 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_array);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_null);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"");
        }
    }
}

void atf_unit::unittest_lib_json_ArrayTokenFalse() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " [ false ] " : "[false]", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 0 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_array);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_false);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"");
        }
    }
}

void atf_unit::unittest_lib_json_ArrayTokenTrue() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " [ true ] " : "[true]", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 0 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_array);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_true);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"");
        }
    }
}

void atf_unit::unittest_lib_json_ArraySimpleNumber() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " [ 1 ] " : "[1]", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 0 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_array);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_number);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"1");
        }
    }
}

void atf_unit::unittest_lib_json_ArraySimpleString() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " [ \"abc\" ] " : "[\"abc\"]", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 0 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_array);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_string);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"abc");
        }
    }
}

void atf_unit::unittest_lib_json_ArrayEmptyArray() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " [ [ ] ] " : "[[]]", by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 0 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_array);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_array);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"");
        }
    }
}

void atf_unit::unittest_lib_json_ArrayEmptyObject() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser, with_blanks ? " [ { } ] " : "[{}]", by_one_char);

        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 1 && c_child_N(*c_child_Find(*parser.root_node,0)) == 0 ;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_array);
            TESTCMP(parser.root_node->value,"");
            TESTCMP(c_child_Find(*parser.root_node,0)->type,lib_json_FNode_type_object);
            TESTCMP(c_child_Find(*parser.root_node,0)->value,"");
        }
    }
}

void atf_unit::unittest_lib_json_ArrayAll() {
    frep_(by_one_char,2) frep_(with_blanks,2) {
        lib_json::FParser parser;
        InvokeParser(parser
                     , with_blanks ? " [ null , false , true , 1 , \"abc\" , [ ] , { } ] "
                     : "[null,false,true,1,\"abc\",[],{}]"
                     , by_one_char);
        TESTCMP(JsonParseOkQ(parser),true);
        bool ok = parser.root_node && c_child_N(*parser.root_node) == 7;
        TESTCMP(ok,true);
        if (ok) {
            TESTCMP(parser.root_node->type,lib_json_FNode_type_array);
            TESTCMP(parser.root_node->value,"");
            frep_(i,7) {
                u32 type;
                const char *value;
                switch (i) {
                case 1:  type = lib_json_FNode_type_false  ; value = ""    ; break;
                case 2:  type = lib_json_FNode_type_true   ; value = ""    ; break;
                case 3:  type = lib_json_FNode_type_number ; value = "1"   ; break;
                case 4:  type = lib_json_FNode_type_string ; value = "abc" ; break;
                case 5:  type = lib_json_FNode_type_array  ; value = ""    ; break;
                case 6:  type = lib_json_FNode_type_object ; value = ""    ; break;
                default: type = lib_json_FNode_type_null   ; value = ""    ; // case 0
                }
                TESTCMP(c_child_Find(*parser.root_node,i)->type,type);
                TESTCMP(c_child_Find(*parser.root_node,i)->value,value);
                TESTCMP(c_child_N(*c_child_Find(*parser.root_node,i)),0);
            }
        }
    }
}

void atf_unit::unittest_lib_json_Typical() {
    lib_json::FParser parser;
    static const char *secstr = "throw 'allowIllegalResourceCall is false.';";
    static const char *in = "{"
        "\"id\":1000,"
        "\"id_str\":\"1000\","
        "\"name\":\"Object\","
        "\"methods\":[\"GET\",\"PUT\"],"
        "\"collections\":[],"
        "\"fields\":{"
        "\"field1\":null,"
        "\"field2\":false,"
        "\"field3\":true"
        "}"

        "}";
    tempstr parser_in;
    parser_in << secstr << in;
    JsonParse(parser,parser_in);
    JsonParse(parser,"");
    TESTCMP(JsonParseOkQ(parser),true);
    // basically check what we get
    TESTCMP(strptr_Get(parser.root_node,"id"),"1000");
    TESTCMP(i32_Get(parser.root_node,"id"), 1000);
    TESTCMP(u32_Get(parser.root_node,"id"), 1000);
    TESTCMP(i32_Get(parser.root_node,"id_str"), 1000);
    TESTCMP(u32_Get(parser.root_node,"id_str"), 1000);
    TESTCMP(strptr_Get(parser.root_node,"name"),"Object");
    TESTCMP(strptr_Get(parser.root_node,"fields.field1"),"");
    TESTCMP(strptr_Get(parser.root_node,"fields.field2"),"0");
    TESTCMP(i32_Get(parser.root_node,"fields.field2"), 0);
    TESTCMP(strptr_Get(parser.root_node,"fields.field3"),"1");
    TESTCMP(i32_Get(parser.root_node,"fields.field3"), 1);
    lib_json::FNode *methods = node_GetArray(parser.root_node,"methods");
    bool ok = methods && c_child_N(*methods) == 2;
    TESTCMP(ok,true);
    if (ok) {
        TESTCMP(c_child_Find(*methods,0)->value,"GET");
        TESTCMP(c_child_Find(*methods,1)->value,"PUT");
    }
    lib_json::FNode *collections = node_GetArray(parser.root_node,"collections");
    ok = collections && c_child_N(*collections) == 0;
    // and now loop over serialization
    tempstr text;
    JsonSerialize(parser.root_node,text);
    TESTCMP(text,in);// should be the same as input
}

void atf_unit::unittest_lib_json_CtrlCharEscape() {// Control char escape
    lib_json::FParser parser;
    static const char value[] = "\0\001\002\003\004\x1f";
    lib_json::FNode *s = &lib_json::NewStringNode(NULL,"",strptr(value,_array_count(value)-1));
    tempstr text;
    JsonSerialize(s,text);
    TESTCMP(text,"\"\\u0000\\u0001\\u0002\\u0003\\u0004\\u001F\"");
    JsonParse(parser,text);
    JsonParse(parser,"");
    TESTCMP(JsonParseOkQ(parser),true);
    bool ok = parser.root_node && parser.root_node->type == lib_json_FNode_type_string;
    if (ok) {
        TESTCMP(parser.root_node->value,strptr(value,_array_count(value)-1));
    }
}

// Serialize a string holding a stray continuation byte, a valid two-byte sequence and a
// truncated one, and check that the valid sequence is copied, each bad byte becomes
// U+FFFD, and the result parses back.
void atf_unit::unittest_lib_json_InvalidUtf8() {
    lib_json::FParser parser;
    tempstr text;
    lib_json::JsonSerializeString("a\xff" "\xc3\xa9" "\xc3" "b", text);
    TESTCMP(text,"\"a\\uFFFD\xc3\xa9\\uFFFDb\"");
    JsonParse(parser,text);
    JsonParse(parser,"");
    TESTCMP(JsonParseOkQ(parser),true);
    bool ok = parser.root_node && parser.root_node->type == lib_json_FNode_type_string;
    TESTCMP(ok,true);
    if (ok) {
        TESTCMP(parser.root_node->value,"a\xef\xbf\xbd\xc3\xa9\xef\xbf\xbd" "b");
    }
}

void atf_unit::unittest_lib_json_ErrorBadToken1() {
    lib_json::FParser parser;
    JsonParse(parser,"x");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBadToken2() {
    lib_json::FParser parser;
    JsonParse(parser,"nullx");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBadNumber() {
    lib_json::FParser parser;
    JsonParse(parser,"123x");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBadString1() {
    lib_json::FParser parser;
    JsonParse(parser,"\"ab");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBadString2() {
    lib_json::FParser parser;
    JsonParse(parser,"\"\\\"");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBadString3() {
    lib_json::FParser parser;
    JsonParse(parser,"\"\\z\"");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBadUString1() {
    lib_json::FParser parser;
    JsonParse(parser,"\"\\u\"");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBadUString2() {
    lib_json::FParser parser;
    JsonParse(parser,"\"\\u1\"");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBadUString3() {
    lib_json::FParser parser;
    JsonParse(parser,"\"\\u100x\"");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBadUString4() {
    lib_json::FParser parser;
    JsonParse(parser,"\"\\ud800x\\udc00\"");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBadUString5() {
    lib_json::FParser parser;
    JsonParse(parser,"\"\\ud800\\ufc00\"");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBadUString6() {
    lib_json::FParser parser;
    JsonParse(parser,"\"\\ud800\\ufc00\"");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBadUString7() {
    lib_json::FParser parser;
    JsonParse(parser,"\"\\ud800\\x\"");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch1() {
    lib_json::FParser parser;
    JsonParse(parser,"{");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch2() {
    lib_json::FParser parser;
    JsonParse(parser,"}");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch3() {
    lib_json::FParser parser;
    JsonParse(parser,"[");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch4() {
    lib_json::FParser parser;
    JsonParse(parser,"]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch5() {
    lib_json::FParser parser;
    JsonParse(parser,"{]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch6() {
    lib_json::FParser parser;
    JsonParse(parser,"{]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch7() {
    lib_json::FParser parser;
    JsonParse(parser,"{{{}}");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch8() {
    lib_json::FParser parser;
    JsonParse(parser,"{{}}}");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch9() {
    lib_json::FParser parser;
    JsonParse(parser,"[[[]]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch10() {
    lib_json::FParser parser;
    JsonParse(parser,"[[]]]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch11() {
    lib_json::FParser parser;
    JsonParse(parser,"{[{]}");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch12() {
    lib_json::FParser parser;
    JsonParse(parser,"{[}]}");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch13() {
    lib_json::FParser parser;
    JsonParse(parser,"[{[}]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBrMismatch14() {
    lib_json::FParser parser;
    JsonParse(parser,"[{]}]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorArrayComma1() {
    lib_json::FParser parser;
    JsonParse(parser,"[null null]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorArrayComma2() {
    lib_json::FParser parser;
    JsonParse(parser,"[null,,null]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorArrayComma3() {
    lib_json::FParser parser;
    JsonParse(parser,"[null,null,]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorArrayComma4() {
    lib_json::FParser parser;
    JsonParse(parser,"[,null,null]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorObjectComma1() {
    lib_json::FParser parser;
    JsonParse(parser,"{\"a\":null\"b\":null]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorObjectComma2() {
    lib_json::FParser parser;
    JsonParse(parser,"{\"a\":null,,\"b\":null]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorObjectComma3() {
    lib_json::FParser parser;
    JsonParse(parser,"{\"a\":null,\"b\":null,]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorObjectComma4() {
    lib_json::FParser parser;
    JsonParse(parser,"{,\"a\":null,\"b\":null]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBareComma() {
    lib_json::FParser parser;
    JsonParse(parser,",");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBareValuesWithComma() {
    lib_json::FParser parser;
    JsonParse(parser,"\"a\",\"b\"");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorObjectNoValue() {
    lib_json::FParser parser;
    JsonParse(parser,"{\"a\"}");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorObjectColon1() {
    lib_json::FParser parser;
    JsonParse(parser,"{\"a\"\"b\"}");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorObjectColon2() {
    lib_json::FParser parser;
    JsonParse(parser,"{\"a\"::\"b\"}");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorObjectColon3() {
    lib_json::FParser parser;
    JsonParse(parser,"{:\"a\":\"\b\"}");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorObjectColon4() {
    lib_json::FParser parser;
    JsonParse(parser,"{\"a\":\"\b\":}");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorObjectColon5() {
    lib_json::FParser parser;
    JsonParse(parser,"{:}");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBareColon() {
    lib_json::FParser parser;
    JsonParse(parser,":");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorArrayColon() {
    lib_json::FParser parser;
    JsonParse(parser,"[\"a\":\"b\"]");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorBareValuesWithColon() {
    lib_json::FParser parser;
    JsonParse(parser,"\"a\":\"b\"");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_ErrorObjectDupField() {
    lib_json::FParser parser;
    JsonParse(parser,"{\"a\":\"b\",\"a\":\"b\"}");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

void atf_unit::unittest_lib_json_FmtJson_u64_0() {
    lib_json::FNode *node = u64_FmtJson(u64(0),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"0");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_u64_max() {
    lib_json::FNode *node = u64_FmtJson(u64(18446744073709551615ULL),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"18446744073709551615");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_u32_0() {
    lib_json::FNode *node = u32_FmtJson(u32(0),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"0");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_u32_max() {
    lib_json::FNode *node = u32_FmtJson(u32(4294967295),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"4294967295");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_u16_0() {
    lib_json::FNode *node = u16_FmtJson(u16(0),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"0");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_u16_max() {
    lib_json::FNode *node = u16_FmtJson(u16(65535),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"65535");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_u8_0() {
    lib_json::FNode *node = u8_FmtJson(u8(0),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"0");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_u8_max() {
    lib_json::FNode *node = u8_FmtJson(u8(255),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"255");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_i64_min() {
    lib_json::FNode *node = i64_FmtJson(i64(0x8000000000000000ULL),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"-9223372036854775808");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_i64_max() {
    lib_json::FNode *node = i64_FmtJson(i64(9223372036854775807),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"9223372036854775807");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_i32_min() {
    lib_json::FNode *node = i32_FmtJson(i32(-2147483648),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"-2147483648");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_i32_max() {
    lib_json::FNode *node = i32_FmtJson(i32(2147483647),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"2147483647");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_i16_min() {
    lib_json::FNode *node = i16_FmtJson(i16(-32768),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"-32768");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_i16_max() {
    lib_json::FNode *node = i16_FmtJson(i16(32767),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"32767");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_i8_min() {
    lib_json::FNode *node = i8_FmtJson(i8(-128),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"-128");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_i8_max() {
    lib_json::FNode *node = i8_FmtJson(i8(127),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"127");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_double_prec() {
    lib_json::FNode *node = double_FmtJson(double(1.00001e-10),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"1.00001e-10");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_float_prec() {
    lib_json::FNode *node = float_FmtJson(float(1.00001e-10),NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"1.00001e-10");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_bool_true() {
    lib_json::FNode *node = bool_FmtJson(true,NULL);
    TESTCMP(node->type,lib_json_FNode_type_true);
    TESTCMP(node->value,"");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_bool_false() {
    lib_json::FNode *node = bool_FmtJson(false,NULL);
    TESTCMP(node->type,lib_json_FNode_type_false);
    TESTCMP(node->value,"");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_char() {
    {
        lib_json::FNode *node = strptr_FmtJson(strptr("abc"),NULL);
        TESTCMP(node->type,lib_json_FNode_type_string);
        TESTCMP(node->value,"abc");
        node_Delete(*node);
    }
    {
        lib_json::FNode *node = char_FmtJson(char('X'),NULL);
        TESTCMP(node->type,lib_json_FNode_type_string);
        TESTCMP(node->value,"X");
        node_Delete(*node);
    }
    {
        cstring temp("abc");
        lib_json::FNode *node = cstring_FmtJson(temp,NULL);
        TESTCMP(node->type,lib_json_FNode_type_string);
        TESTCMP(node->value,"abc");
        node_Delete(*node);
    }
}

void atf_unit::unittest_lib_json_FmtJson_TypeA() {
    atf_unit::TypeA x;
    x.typea = 100;
    lib_json::FNode *node = TypeA_FmtJson(x,NULL);
    TESTCMP(node->type,lib_json_FNode_type_number);
    TESTCMP(node->value,"100");
    node_Delete(*node);
}

// A record standing on a single array field prints as that array, and each element is a
// string, because Smallstr20 has no Json cfmt and prints through Print.
void atf_unit::unittest_lib_json_FmtJson_Ary() {
    atf_unit::JsonAry x;
    name_Alloc(x) = algo::Smallstr20("abc");
    name_Alloc(x) = algo::Smallstr20("de");
    lib_json::FNode *node = JsonAry_FmtJson(x,NULL);
    TESTCMP(node->type,lib_json_FNode_type_array);
    TESTCMP(c_child_N(*node),2);
    TESTCMP(c_child_Find(*node,0)->type,lib_json_FNode_type_string);
    TESTCMP(c_child_Find(*node,0)->value,"abc");
    TESTCMP(c_child_Find(*node,1)->value,"de");
    tempstr str;
    JsonSerialize(node,str);
    TESTCMP(str,"[\"abc\",\"de\"]");
    node_Delete(*node);
}

void atf_unit::unittest_lib_json_FmtJson_Object() {
    atf_unit::TestJson test_json;
    test_json.fld_bool           = false;
    test_json.fld_u8             = 1;
    test_json.fld_i8             = -1;
    test_json.fld_u16            = 2;
    test_json.fld_i16            = -2;
    test_json.fld_u32            = 3;
    test_json.fld_i32            = -3;
    test_json.fld_u64            = 4 ;
    test_json.fld_i64            = -4;
    test_json.fld_float          = 1.00001e-10;
    test_json.fld_double         = 1.00002e-10;
    test_json.fld_char           = 'x';
    test_json.fld_strptr         = "abc";
    test_json.fld_cstring        = "def";
    test_json.fld_atftypea.typea = 5;
    test_json.fld_atfcstr.val    = "ghi";
    test_json.fld_atfdbl.val     = 1.00003e-10;
    test_json.fld_atftypeb.typea = 6;
    test_json.fld_atftypeb.j     = 7;
    fld_ary_u32_Alloc(test_json)  = 8;
    fld_ary_u32_Alloc(test_json)  = 9;
    fld_ary_name_Alloc(test_json) = algo::Smallstr20("jkl");
    fld_ary_name_Alloc(test_json) = algo::Smallstr20("mno");
    lib_json::FNode *node = TestJson_FmtJson(test_json,NULL);
    TESTCMP(node->type, lib_json_FNode_type_object);
    TESTCMP(c_child_N(*node),20);

    verblog("obj: "<<test_json);
    tempstr str;
    JsonSerialize(node,str);
    verblog("json equivalent: "<<str);

    frep_(i,c_child_N(*node)) {
        lib_json::FNode *field = c_child_Find(*node,i);
        TESTCMP(field->type, lib_json_FNode_type_field);
        const char *name="";
        u32 type=0;
        const char *value="";
        int nchild=0;// grandchildren of the field node: members of an object, elements of an array
        switch (i) {
        case 0:  name = "fld_bool"     ; type = lib_json_FNode_type_false  ; value = ""            ; break;
        case 1:  name = "fld_u8"       ; type = lib_json_FNode_type_number ; value = "1"           ; break;
        case 2:  name = "fld_i8"       ; type = lib_json_FNode_type_number ; value = "-1"          ; break;
        case 3:  name = "fld_u16"      ; type = lib_json_FNode_type_number ; value = "2"           ; break;
        case 4:  name = "fld_i16"      ; type = lib_json_FNode_type_number ; value = "-2"          ; break;
        case 5:  name = "fld_u32"      ; type = lib_json_FNode_type_number ; value = "3"           ; break;
        case 6:  name = "fld_i32"      ; type = lib_json_FNode_type_number ; value = "-3"          ; break;
        case 7:  name = "fld_u64"      ; type = lib_json_FNode_type_number ; value = "4"           ; break;
        case 8:  name = "fld_i64"      ; type = lib_json_FNode_type_number ; value = "-4"          ; break;
        case 9:  name = "fld_float"    ; type = lib_json_FNode_type_number ; value = "1.00001e-10" ; break;
        case 10: name = "fld_double"   ; type = lib_json_FNode_type_number ; value = "1.00002e-10" ; break;
        case 11: name = "fld_char"     ; type = lib_json_FNode_type_string ; value = "x"           ; break;
        case 12: name = "fld_strptr"   ; type = lib_json_FNode_type_string ; value = "abc"         ; break;
        case 13: name = "fld_cstring"  ; type = lib_json_FNode_type_string ; value = "def"         ; break;
        case 14: name = "fld_atftypea" ; type = lib_json_FNode_type_number ; value = "5"           ; break;
        case 15: name = "fld_atfcstr"  ; type = lib_json_FNode_type_string ; value = "ghi"         ; break;
        case 16: name = "fld_atfdbl"   ; type = lib_json_FNode_type_number ; value = "1.00003e-10" ; break;
        case 17: name = "fld_atftypeb" ; type = lib_json_FNode_type_object ; value = ""            ; nchild=2; break;
        case 18: name = "fld_ary_u32"  ; type = lib_json_FNode_type_array  ; value = ""            ; nchild=2; break;
        case 19: name = "fld_ary_name" ; type = lib_json_FNode_type_array  ; value = ""            ; nchild=2; break;
        default: vrfy_(0);
        }

        lib_json::FNode &child = *c_child_Find(*field,0);
        TESTCMP(field->value,name);
        TESTCMP(child.type,type);
        TESTCMP(child.value,value);
        TESTCMP(c_child_N(child),nchild);
    }
    // an array field prints as a JSON array: an element with a Json cfmt prints through it,
    // and one without prints as the string its Print writes
    lib_json::FNode *ary_u32 = c_child_Find(*c_child_Find(*node,18),0);
    TESTCMP(c_child_Find(*ary_u32,0)->type,lib_json_FNode_type_number);
    TESTCMP(c_child_Find(*ary_u32,0)->value,"8");
    TESTCMP(c_child_Find(*ary_u32,1)->value,"9");
    lib_json::FNode *ary_name = c_child_Find(*c_child_Find(*node,19),0);
    TESTCMP(c_child_Find(*ary_name,0)->type,lib_json_FNode_type_string);
    TESTCMP(c_child_Find(*ary_name,0)->value,"jkl");
    TESTCMP(c_child_Find(*ary_name,1)->value,"mno");
    lib_json::FNode *typeb = c_child_Find(*c_child_Find(*node,17),0);
    TESTCMP(c_child_N(*typeb),2);
    frep_(i,c_child_N(*typeb)) {
        lib_json::FNode *field = c_child_Find(*typeb,i);
        TESTCMP(field->type, lib_json_FNode_type_field);
        const char *name="";
        u32 type=0;
        const char *value="";
        switch (i) {
        case 0:  name = "typea"   ; type = lib_json_FNode_type_number ; value = "6"            ; break;
        case 1:  name = "j"       ; type = lib_json_FNode_type_number ; value = "7"            ; break;
        default: vrfy_(0);
        }
        TESTCMP(field->value,name);
        TESTCMP(c_child_Find(*field,0)->type,type);
        TESTCMP(c_child_Find(*field,0)->value,value);
        TESTCMP(c_child_N(*c_child_Find(*field,0)),0);
    }
}

// -----------------------------------------------------------------------------

// Parse an object whose nested object repeats a field name, and check that the
// parser refuses it.
// 1. Parse {"o":{"k":1,"k":[1,2],"j":3},"z":2}; check that the parse fails.
void atf_unit::unittest_lib_json_ErrorNestedDupField() {
    lib_json::FParser parser;
    JsonParse(parser,"{\"o\":{\"k\":1,\"k\":[1,2],\"j\":3},\"z\":2}");
    TESTCMP(JsonParse(parser,""),false); // finalize and check
}

// Parse arrays nested to the node depth limit and one level past it.
// 1. Parse 512 nested arrays; check that the parse succeeds.
// 2. Parse 513 nested arrays; check that the parse fails.
// 3. Parse 300K open brackets; check that the parse fails and the parser frees its tree.
void atf_unit::unittest_lib_json_NestingLimit() {
    {
        lib_json::FParser parser;
        tempstr text;
        char_PrintNTimes('[', text, 512);
        char_PrintNTimes(']', text, 512);
        TESTCMP(JsonParse(parser,text),true);
        TESTCMP(JsonParse(parser,""),true);
    }
    {
        lib_json::FParser parser;
        tempstr text;
        char_PrintNTimes('[', text, 513);
        char_PrintNTimes(']', text, 513);
        JsonParse(parser,text);
        TESTCMP(JsonParse(parser,""),false);
    }
    {
        lib_json::FParser parser;
        tempstr text;
        char_PrintNTimes('[', text, 300*1000);
        JsonParse(parser,text);
        TESTCMP(JsonParse(parser,""),false);
    }
}

// Build a 1M-deep tree of arrays with the node builder, and delete its root.
// 1. Build the chain; check that the deepest node has depth 1M.
// 2. Delete the root; check that the process lives on.
void atf_unit::unittest_lib_json_DeepTreeDelete() {
    lib_json::FNode &root = lib_json::NewArrayNode(NULL);
    lib_json::FNode *node = &root;
    frep_(i,1000*1000) {
        node = &lib_json::NewArrayNode(node);
    }
    TESTCMP(node->depth, u32(1000*1000));
    lib_json::node_Delete(root);
}

// Build the maps of a tool's -tfwant and -tfread with AddMapValue, and compare
// them with GetMapDrift.
// 1. Add a key twice with one value; check that the map holds it once and the
//    exit code stays 0.
// 2. Add a key a second time with another value; check that the map keeps the
//    first value and the exit code is 1.
// 3. Build a read that agrees on one key, differs on one, lacks one and holds
//    one more; check that the drift names the last three, in that order.
void atf_unit::unittest_lib_json_MapDrift() {
    lib_json::FNode &want = lib_json::NewObjectNode(NULL);
    lib_json::FNode &read = lib_json::NewObjectNode(NULL);
    lib_json::AddMapValue(want, "a/1", "x");
    lib_json::AddMapValue(want, "a/1", "x");
    TESTCMP(c_child_N(want), u32(1));
    TESTCMP(algo_lib::_db.exit_code, 0);
    lib_json::AddMapValue(want, "a/1", "y");
    TESTCMP(algo_lib::_db.exit_code, 1);
    algo_lib::_db.exit_code = 0;
    lib_json::AddMapValue(want, "b.2", "x");
    lib_json::AddMapValue(want, "c/3", "x");
    lib_json::AddMapValue(read, "a/1", "x");
    lib_json::AddMapValue(read, "b.2", "z");
    lib_json::AddMapValue(read, "d/4", "x");
    TESTCMP(lib_json::GetMapDrift(&want, &read), tempstr("b.2\nc/3\nd/4\n"));
    TESTCMP(lib_json::GetMapDrift(&want, &want), tempstr(""));
    lib_json::node_Delete(read);
    lib_json::node_Delete(want);
}

// Find a field by a path of one key and by a dotted path, with one result for an object of any
// size.
// 1. Parse an object that holds a literal key "a.b" and a nested a -> b, with 3 fields and
//    with 12.
// 2. Check that the dotted path a.b finds the nested b in both, and the one key x its field.
void atf_unit::unittest_lib_json_NodeFindPath() {
    frep_(k, 2) {
        tempstr text("{\"a.b\":\"literal\",\"a\":{\"b\":\"nested\"},\"x\":\"one\"");
        frep_(i, k == 0 ? 0 : 9) {
            text << ",\"f" << i << "\":" << i;
        }
        text << "}";
        lib_json::FParser parser;
        lib_json::JsonParse(parser, text);
        lib_json::JsonParse(parser, "");
        TESTCMP(lib_json::JsonParseOkQ(parser), true);
        TESTCMP(lib_json::strptr_Get(parser.root_node, "a.b"), algo::strptr("nested"));
        TESTCMP(lib_json::strptr_Get(parser.root_node, "x"), algo::strptr("one"));
    }
}

// Time the parse and the delete of a tree of the size of an OTLP traces batch, 200 spans
// of 8 attributes each (100 KB of JSON, about 13,400 nodes), and print cycles per node.
// 1. Write the text; parse and reset it 50 times, timing the parse and the reset apart.
// 2. Check that the parse holds every span.
void atf_unit::unittest_lib_json_PerfTree() {
    tempstr text("{\"spans\":[");
    frep_(i, 200) {
        text << (i ? "," : "") << "{\"traceId\":\"5b8efff798038103d269b633813fc6" << i << "\",\"name\":\"span-" << i
             << "\",\"kind\":2,\"attributes\":[";
        frep_(a, 8) {
            text << (a ? "," : "") << "{\"key\":\"attr." << a << "\",\"value\":{\"stringValue\":\"value-" << i << "\"}}";
        }
        text << "],\"status\":{}}";
    }
    text << "]}";
    int nrep = 50;
    lib_json::FParser parser;
    u64 parse_cycles = 0;
    u64 reset_cycles = 0;
    u64 nnode = 0;
    frep_(rep, nrep) {
        u64 c = algo::get_cycles();
        lib_json::JsonParseReset(parser);
        reset_cycles += algo::get_cycles() - c;
        u64 nalloc = lib_json::_db.trace.alloc__db_node;
        c = algo::get_cycles();
        vrfy_(lib_json::JsonParse(parser, text));
        parse_cycles += algo::get_cycles() - c;
        nnode = lib_json::_db.trace.alloc__db_node - nalloc;
    }
    prlog("lib_json.PerfTree"
          << Keyval("nodes", nnode)
          << Keyval("parse_per_node", double(parse_cycles) / nrep / nnode)
          << Keyval("reset_per_node", double(reset_cycles) / (nrep - 1) / nnode));
    TESTCMP(c_child_N(*lib_json::node_GetArray(parser.root_node, "spans")), u32(200));
}

// Return the text the print hook of FORM's dmmeta.jsonform row appends for VAL, and set
// FOUND to whether the row exists.
static tempstr PrintForm(const lib_json::Jsonval &in, algo::strptr form, bool &found) {
    tempstr text;
    lib_json::Jsonval val(in);
    val.text = &text;
    lib_json::FJsonform *row = lib_json::ind_jsonform_Find(form);
    found = row != NULL;
    if (row) {
        lib_json::print_Call(*row, val);
    }
    return text;
}

// Print a table of values in each JSON form and check the text.
// 1. Print each form by the hook of its dmmeta.jsonform row, as lib_avro does; check
//    that each text is the form's JSON.
// 2. Check that a real prints in the fewest digits of its double or float, and NaN and the
//    infinities as proto3 strings.
// 3. Check that the typed printers code amc generates calls print a u64 and a float alike.
// 4. Check that none prints nothing and a form no row names is refused.
void atf_unit::unittest_lib_json_JsonForm() {
    bool found = false;
    lib_json::Jsonval val;
    val.i = -5;
    TESTCMP(PrintForm(val, "int", found), "-5");
    TESTCMP(PrintForm(val, "quoted", found), "\"-5\"");
    val.i = -1;
    TESTCMP(PrintForm(val, "uint", found), "18446744073709551615");
    TESTCMP(PrintForm(val, "bool", found), "true");
    TESTCMP(PrintForm(val, "null", found), "null");
    val.dec = 1250;
    val.scale = 2;
    TESTCMP(PrintForm(val, "decimal", found), "12.50");
    val.bytes = algo::strptr("\x01\xab\x03", 3);
    TESTCMP(PrintForm(val, "binary", found), "\"\\u0001\xc2\xab\\u0003\"");
    TESTCMP(PrintForm(val, "base64", found), "\"AasD\"");
    TESTCMP(PrintForm(val, "hex", found), "\"01ab03\"");
    val.bytes = "a\"b";
    TESTCMP(PrintForm(val, "string", found), "\"a\\\"b\"");

    val.d = 0.1;
    TESTCMP(PrintForm(val, "real", found), "0.1");
    val.d = 2;
    TESTCMP(PrintForm(val, "real", found), "2");
    val.d = 1e100;
    TESTCMP(PrintForm(val, "real", found), "1e+100");
    val.f32 = true;
    val.d = double(0.1f);
    TESTCMP(PrintForm(val, "real", found), "0.1");
    val.f32 = false;
    val.d = NAN;
    TESTCMP(PrintForm(val, "real", found), "\"NaN\"");
    val.d = INFINITY;
    TESTCMP(PrintForm(val, "real", found), "\"Infinity\"");
    val.d = -INFINITY;
    TESTCMP(PrintForm(val, "real", found), "\"-Infinity\"");

    tempstr text;
    lib_json::JsonFormQuoted(text, u64(18446744073709551615ULL));
    lib_json::JsonFormReal(text, 0.1f);
    TESTCMP(text, "\"18446744073709551615\"0.1");

    TESTCMP(PrintForm(val, "none", found), "");
    TESTCMP(found, true);
    TESTCMP(PrintForm(val, "nosuchform", found), "");
    TESTCMP(found, false);
}

// --------------------------------------------------------------------------------

// Scan a JSON object with no tree: a plain key, an escaped key, a skipped array, a scalar of
// each type, then a text missing a colon.
// 1. Scan {"a": 1, ...}; check that key a is a view into the text and its value the number 1.
// 2. Check that the key bA reads as bA from the key buffer, and its value as the string x.
// 3. Skip the array of key c; check that the scan stands at key e, whose value is true.
// 4. Check that the scan read the whole text.
// 5. Scan {"a" 1}; check that the missing colon is a fault and the scan is not done.
// 6. End the scan; check that it deletes its token node.
void atf_unit::unittest_lib_json_Scan() {
    lib_json::FScan scan;
    strptr text(" {\"a\": 1, \"b\\u0041\": \"x\", \"c\": [1, {\"d\": null}], \"e\": true} ");
    lib_json::ScanStart(scan, text);
    lib_json::ScanTake(scan, '{');
    strptr key(lib_json::ScanKey(scan));
    TESTCMP(key, "a");
    TESTCMP(key.elems > text.elems && key.elems < text.elems + elems_N(text), true);
    lib_json::ScanTake(scan, ':');
    lib_json::ScanScalar(scan);
    TESTCMP(scan.tok->type, lib_json_FNode_type_number);
    TESTCMP(scan.tok->value, "1");
    TESTCMP(lib_json::ScanSepMaybe(scan, '}'), true);

    TESTCMP(lib_json::ScanKey(scan), "bA");
    TESTCMP(scan.keybuf, "bA");
    lib_json::ScanTake(scan, ':');
    lib_json::ScanScalar(scan);
    TESTCMP(scan.tok->type, lib_json_FNode_type_string);
    TESTCMP(scan.tok->value, "x");
    TESTCMP(lib_json::ScanSepMaybe(scan, '}'), true);

    TESTCMP(lib_json::ScanKey(scan), "c");
    lib_json::ScanTake(scan, ':');
    lib_json::ScanSkip(scan, 1);
    TESTCMP(lib_json::ScanSepMaybe(scan, '}'), true);
    TESTCMP(lib_json::ScanKey(scan), "e");
    lib_json::ScanTake(scan, ':');
    lib_json::ScanScalar(scan);
    TESTCMP(scan.tok->type, lib_json_FNode_type_true);
    TESTCMP(lib_json::ScanSepMaybe(scan, '}'), false);
    TESTCMP(lib_json::ScanDoneMaybe(scan), true);

    lib_json::ScanStart(scan, "{\"a\" 1}");
    lib_json::ScanTake(scan, '{');
    lib_json::ScanKey(scan);
    lib_json::ScanTake(scan, ':');
    TESTCMP(scan.ok, false);
    TESTCMP(lib_json::ScanDoneMaybe(scan), false);

    u64 ndel = lib_json::_db.trace.del__db_node;
    lib_json::FScan_Uninit(scan);
    TESTCMP(lib_json::_db.trace.del__db_node, ndel + 1);
    TESTCMP(scan.tok == NULL, true);
}
