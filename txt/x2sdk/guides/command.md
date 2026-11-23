## Running a cluster command from your program
<a href="#running-a-cluster-command-from-your-program"></a>

The x2cli library opens, publishes, reads and syncs.  Anything else that `x2cli` does, such as creating a stream or changing its ACL, is a command line, and your program can send one as a `UGCmdMsg`.  The gateway answers with `GUCmdOutputMsg` messages, and the last one, `x2rest.Cmdstat`, carries the verdict: `status:0` when the command succeeded.  In Go, from the event handler:

```go
case x2.AuthOk:
	msg := x2gen.UGCmdMsg{RequestId: c.RequestId(1), Payload: []byte("path /public/orders -create -npart:3")}
	frame := make([]byte, msg.Size())
	msg.Encode(frame)
	c.Send(frame)
case x2.GwMsg:
	if binary.LittleEndian.Uint32(e.Msg) == x2gen.GUCmdOutputMsg_Type {
		var out x2gen.GUCmdOutputMsg
		if out.Decode(e.Msg) == nil && strings.HasPrefix(string(out.Text), "x2rest.Cmdstat") {
			fmt.Println(string(out.Text)) // x2rest.Cmdstat  status:0 ...
		}
	}
```

Every language's generated codec has the same two messages.  [Run a command](/txt/protocol/x2/README.md#run-a-command) describes the answer.
