## lib_curl - covers curl_easy
<a href="#lib_curl"></a>

All uses of lib_curl are covered in unittest:lib_curl.% <br/>. unittest is based on the lib_curl::PrintCurlResp <br/>
An insight for debugging is that lib_curl::PrintCurlResp function produces functional curlrc text. <br/>
If it is saved in, say xyz, than curl --config xyz will execute it as if it is a full curl command line <br/>
The tests send their requests to an HTTP echo server at 127.0.0.1:8080, and they
run with no server there, so each one records a failed request.  To see a real
answer, start an echo server on that port and replay a test's saved request <br/>
$curl --config test/atf_unit/lib_curl.GET_Echo
