## lib_http: Rules
<a href="#lib_http-rules"></a>

`lib_http` decodes HTTP/1 request heads and encodes responses.  doc, llt
and the gateways link it.  Its rules are `dev.llrule` rows (`llrule lib_http`)
and the comments of `cpp/lib_http/lib_http.cpp`: `GetMsgLen` measures a head
and states its cost, and `SetRequestHeader` states which repeated header a
request may carry.

Why the rows hold: resetting POS to 0 on consume (`lib_http.pos`) makes a
head that arrives in many reads cost time in proportion to its length; a proxy
in front that read the other copy of a repeated header (`lib_http.repeat`)
would forward a different request.
