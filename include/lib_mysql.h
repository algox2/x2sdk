// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2023 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2013 AlgoEngineering LLC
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
// Target: lib_mysql (lib) -- Mysql adaptor
// Exceptions: NO
// Header: include/lib_mysql.h
//

#pragma once
#include "include/algo.h"
#include "include/gen/lib_mysql_gen.h"
#include "include/gen/lib_mysql_gen.inl.h"
#include <mariadb/mysql.h>
//typedef struct st_mysql MYSQL;
//typedef struct st_mysql_res MYSQL_RES;

namespace lib_mysql { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib/lib_mysql.cpp
    //

    // Append RHS to LHS as one SQL token for connection CONN.  QUOTES is the quote:
    // ' or " writes a literal escaped by mysql_real_escape_string; ` writes an
    // identifier with each backtick doubled; zero writes RHS bare.
    void MPrintQuoted(cstring &lhs, MYSQL *conn, strptr rhs, char quotes);

    // Replace the next parameter of query LHS, its first ? outside a quoted region, with Y
    // quoted by MPrintQuoted with QUOTES.  Parameters bind left to right, and a ? inside a
    // value bound earlier stays part of that value.
    void MBind(MYSQL *conn, cstring &lhs, strptr y, char quotes);

    // Execute query and access result.  Discard the previous result, if present, or
    // mysql fails with "Commands out of sync; you can't run this command now".
    void MQuery(MYSQL *conn, strptr query, lib_mysql::Res &res);
    //     (user-implemented function, prototype is in amc-generated header)
    // void mysql_Cleanup(); // dmmeta.ffunc:lib_mysql.FDb.mysql.Cleanup
    // void res_Cleanup(lib_mysql::Res &res); // dmmeta.ffunc:lib_mysql.Res.res.Cleanup
}
