## lib_rl: the rules
<a href="#lib_rl-the-rules"></a>

`lib_rl` is the line editor that interactive command shells read their commands through.  Its rules are
`dev.llrule` rows (`llrule lib_rl`) and the comments of `cpp/lib_rl/lib_rl.cpp`.

### lib_rl links no system library
<a href="#lib_rl-links-no-system-library"></a>

Reason for `lib_rl.syslib`: a distribution ships lib_rl and the shells that link it under the Apache license, and a program that
links GNU readline is a GPL program, whatever its own sources say.  So the
editor is written here, on termios alone.  The cost is the editor itself: about
a thousand lines that a readline build would leave out, and only the emacs keys
it implements.  apm enforces the general form of this rule: an open-source
package refuses a target that links a system library whose `dev.license` is
copyleft.

### Terminal state and the read step
<a href="#terminal-state-and-the-read-step"></a>

- `lib_rl.setstate`: a toggle outside SetState can leave the user's shell without echo after a crash.
- `lib_rl.drain`: bytes can wait in the stdio buffer where the iohook never fires; a shell keeps its read step armed.
