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
// Target: lib_x2cli (lib) -- Client library for connecting to X2
// Exceptions: yes
// Source: cpp/lib_x2cli/instance.cpp
//
// The local instance: the cluster this machine created, found by its directory.  x2fs
// writes data/atfdb/var.ssim there, with the port vars (one atfdb.var row per gateway
// port, ip and path, plus x2env, the cluster's name), and data/atfdb/token.ssim, with
// one x2db.token row per configured principal.  This file finds the directory and
// reads both files into the var table, FDb.var, so a client and x2cfg agree on which
// instance is local.  The client finds the instance in process and runs no other program
// to do it, so a client built from x2sdk, which carries no x2cfg, resolves a short -gw and
// an instance token the same way.  Both files are read as generic tuples, because
// lib_x2cli does not carry the atfdb or x2db schema.  A file that is absent or unreadable
// reads as no file.  The clients in other languages repeat this rule (llrule
// lib_x2cli.instance).

#include "include/algo.h"
#include "include/lib_x2cli.h"
#include <limits.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <errno.h>
#ifdef __APPLE__
#include <sys/acl.h>
#endif
#include <grp.h>
#include <pwd.h>
#include <unistd.h>

// TRUE when GID, named GROUP_NAME, is the private group of the owner OWNER_NAME, whose
// primary group is OWNER_GID: GID is that primary group, it carries the owner's name, MEMBERS
// (the group's listed member names, separated by spaces) names nobody but the owner, and
// OTHER_GIDS (the primary gids of every other account, in decimal, separated by spaces) does
// not hold GID.  A group write bit for such a group lets no other account write.  The name
// test stands in for the accounts a lookup cannot list: a directory service (sssd, winbind)
// lists none of its accounts by default, so a group shared with them reads as unshared, and
// only the private group a user's own account makes (named after the user) is admitted.  A
// pure test; PrivateGroupQ reads the system's tables.
bool lib_x2cli::PrivateGroupRuleQ(u32 gid, algo::strptr group_name, u32 owner_gid, algo::strptr owner_name, algo::strptr members, algo::strptr other_gids) {
    bool ret = gid == owner_gid && group_name == owner_name;
    ind_beg(algo::Word_curs, member, members) {
        ret = ret && member == owner_name;
    }ind_end;
    ind_beg(algo::Word_curs, other, other_gids) {
        u32 other_gid = 0;
        ret = ret && !(u32_ReadStrptrMaybe(other_gid, other) && other_gid == gid);
    }ind_end;
    return ret;
}

// Return how many group entries the system lists with gid GID.  Two names that map one gid
// (a local `alice:x:1000:` and a directory service's `devs:x:1000:bob`) are one group to the
// kernel, so the members of either may write what the group may.  The count sees a directory
// service's entry only when the service enumerates its groups, which sssd and winbind do not by
// default; NSS has no lookup of every group of one gid, so there the name test of
// PrivateGroupRuleQ is what stands.
static int GroupEntryN(gid_t gid) {
    int ret = 0;
    setgrent();
    for (struct group *grp = getgrent(); grp != NULL; grp = getgrent()) {
        ret += grp->gr_gid == gid;
    }
    endgrent();
    return ret;
}

// TRUE when GID is the effective user's private group (PrivateGroupRuleQ), judged on the
// group's member list and on the primary group of every other account the system lists.  A
// gid that more than one group name maps to (GroupEntryN) is no private group, whichever entry a
// lookup returns, so every port judges it alike.
static bool PrivateGroupQ(gid_t gid) {
    struct passwd *self = getpwuid(geteuid());
    tempstr owner_name(self ? self->pw_name : "");
    u32 owner_gid = self ? u32(self->pw_gid) : u32(-1);
    struct group *grp = GroupEntryN(gid) > 1 ? NULL : getgrgid(gid);
    tempstr members;
    for (int i = 0; grp && grp->gr_mem[i] != NULL; i++) {
        members << grp->gr_mem[i] << " ";
    }
    tempstr other_gids;
    setpwent();
    for (struct passwd *pw = getpwent(); pw != NULL; pw = getpwent()) {
        if (pw->pw_uid != geteuid()) {
            other_gids << u32(pw->pw_gid) << " ";
        }
    }
    endpwent();
    return self && grp && lib_x2cli::PrivateGroupRuleQ(u32(gid), grp->gr_name, owner_gid, owner_name, members, other_gids);
}

// TRUE when ERR, the errno of a failed probe for an ACL, says the path carries none: the attribute
// is absent (ENODATA, which is ENOATTR; ENOENT from macOS acl_get_file) or the file system keeps no
// such attribute (ENOTSUP, EOPNOTSUPP).  Any other error (EACCES from an NFSv4 server that denies
// READ_ACL, EIO) leaves an entry granting write possible, so the path is refused.  A pure test.
bool lib_x2cli::AclAbsentErrQ(int err) {
    return err == ENODATA || err == ENOENT || err == ENOTSUP || err == EOPNOTSUPP;
}

#ifdef __linux__
// Return 1 when PATH carries the extended attribute NAME, with a value or an empty one, 0 when it
// does not (AclAbsentErrQ), and -1 when the probe failed otherwise.
static int XattrProbe(algo::strptr path, const char *name) {
    errno = 0;
    ssize_t n = getxattr(Zeroterm(tempstr(path)), name, NULL, 0);
    return n >= 0 ? 1 : lib_x2cli::AclAbsentErrQ(errno) ? 0 : -1;
}
// Return 1 when PATH carries a POSIX access ACL (system.posix_acl_access), 0 when it carries
// none, and -1 when the probe failed (XattrProbe).
static int PosixAclProbe(algo::strptr path) {
    return XattrProbe(path, "system.posix_acl_access");
}
// Return 1 when PATH carries an ACL of a form the judge reads no entry of, which may grant write
// whatever the mode says: an NFSv4 ACL (an NFSv4 mount: system.nfs4_acl; ZFS with acltype=nfsv4:
// system.nfs4_acl_xdr) or a rich ACL (system.richacl); 0 when it carries none; -1 when a probe
// failed and none was found (XattrProbe).
static int ForeignAclProbe(algo::strptr path) {
    int nfs4 = XattrProbe(path, "system.nfs4_acl");
    int xdr = XattrProbe(path, "system.nfs4_acl_xdr");
    int rich = XattrProbe(path, "system.richacl");
    return nfs4 == 1 || xdr == 1 || rich == 1 ? 1 : nfs4 == -1 || xdr == -1 || rich == -1 ? -1 : 0;
}
// Linux reads the access ACL, so a group write bit passes for the user's private group.
static const bool acl_read = true;
#elif defined(__APPLE__)
// macOS keeps no POSIX access ACL of its own form.
static int PosixAclProbe(algo::strptr) {
    return 0;
}
// Return 1 when PATH, followed through a link as stat follows it, carries a macOS extended ACL
// (chmod +a) entry that allows any account, the owner's included, to write it: to write or append
// (add a file or a subdirectory), delete it or a child, change the ACL or take ownership; 0 when
// it carries none, since a deny entry only narrows what the mode grants; -1 when the read failed
// otherwise (AclAbsentErrQ).  An entry whose fields do not read counts as one that allows.  The
// owner's entry is refused too, so every port judges alike: the Go port reads no principal.
static int ForeignAclProbe(algo::strptr path) {
    errno = 0;
    acl_t acl = acl_get_file(Zeroterm(tempstr(path)), ACL_TYPE_EXTENDED);
    int ret = acl || lib_x2cli::AclAbsentErrQ(errno) ? 0 : -1;
    acl_entry_t entry;
    for (int id = ACL_FIRST_ENTRY; acl && ret == 0 && acl_get_entry(acl, id, &entry) == 0; id = ACL_NEXT_ENTRY) {
        acl_tag_t tag;
        acl_permset_t perms;
        bool allow = acl_get_tag_type(entry, &tag) != 0 || tag != ACL_EXTENDED_DENY;
        bool write = acl_get_permset(entry, &perms) != 0;
        if (!write) {
            write = acl_get_perm_np(perms, ACL_WRITE_DATA) == 1 || acl_get_perm_np(perms, ACL_APPEND_DATA) == 1
                || acl_get_perm_np(perms, ACL_DELETE_CHILD) == 1 || acl_get_perm_np(perms, ACL_WRITE_SECURITY) == 1
                || acl_get_perm_np(perms, ACL_CHANGE_OWNER) == 1 || acl_get_perm_np(perms, ACL_DELETE) == 1;
        }
        if (allow && write) {
            ret = 1;
        }
    }
    if (acl) {
        acl_free(acl);
    }
    return ret;
}
// The access ACL is not read here, and every group write bit is refused with the chmod remedy.
static const bool acl_read = false;
#else
// Off Linux and macOS no ACL is read, and every group write bit is refused with the chmod
// remedy, as the TypeScript and Java ports do.
static int PosixAclProbe(algo::strptr) {
    return 0;
}
static int ForeignAclProbe(algo::strptr) {
    return 0;
}
static const bool acl_read = false;
#endif

// Return why the file or directory PATH may hold what another account wrote, or an empty
// string when no other account may write it, so its content is the operator's or root's: its
// owner is the effective user or root, other users have no write bit, and a group write bit is
// allowed only for the user's private group (PrivateGroupQ), which a umask of 002 gives a
// checkout.  With a shared group, any member could plant a gateway, and an owner that is
// another account may write it at will, whatever its mode.  The reason names the remedy.
static tempstr PathRefusal(algo::strptr path) {
    struct stat st;
    tempstr ret;
    if (stat(Zeroterm(tempstr(path)), &st) != 0) {
        ret << "it is missing";
    } else if (st.st_uid != geteuid() && st.st_uid != 0) {
        struct passwd *owner = getpwuid(st.st_uid);
        ret << "another account owns it (";
        if (owner) {
            ret << owner->pw_name;
        } else {
            ret << "uid " << u32(st.st_uid);
        }
        ret << "); name the instance with -initdir or X2INITDIR";
    } else if (ForeignAclProbe(path) == 1) {
        ret << "an ACL lets another account write it, or is an NFSv4 or rich ACL, whose entries this judge does not read;"
            << " name the instance with -initdir or X2INITDIR";
    } else if (ForeignAclProbe(path) == -1 || ((st.st_mode & S_IWGRP) != 0 && PosixAclProbe(path) == -1)) {
        // an ACL the probe could not read may hold an entry granting write
        ret << "its ACL could not be read, and it may let another account write it; name the instance with -initdir or X2INITDIR";
    } else if ((st.st_mode & S_IWGRP) != 0 && PosixAclProbe(path) == 1) {
        // Under an access ACL the group bits show the ACL's mask, so a group write bit says
        // a named user or group may write, whatever the owning group is.
        ret << "a POSIX ACL may let another account write it; run setfacl -b " << algo::GetFullPath(path)
            << ", or name the instance with -initdir or X2INITDIR";
    } else if ((st.st_mode & S_IWOTH) != 0 || ((st.st_mode & S_IWGRP) != 0 && (!acl_read || !PrivateGroupQ(st.st_gid)))) {
        ret << "another account may write it; run chmod g-w,o-w " << algo::GetFullPath(path)
            << ", or name the instance with -initdir or X2INITDIR";
    }
    return ret;
}

// TRUE when no other account may write PATH (PathRefusal).
static bool OwnPathQ(algo::strptr path) {
    return ch_N(PathRefusal(path)) == 0;
}

// Return PATH resolved to its physical form: absolute, every symlink followed, the way the kernel
// reaches it now; or an empty path when it is missing.
static tempstr RealPath(algo::strptr path) {
    char buf[PATH_MAX];
    tempstr ret;
    if (realpath(Zeroterm(tempstr(path)), buf)) {
        ret = algo::strptr(buf);
    }
    return ret;
}

// TRUE when no other account may replace ENTRY, a name in the directory DIR, by a rename or a
// delete and a create in DIR: no other account may write DIR (OwnPathQ), or DIR is sticky and
// owned by the effective user or root, and ENTRY is owned by the effective user or root, since
// a sticky directory lets an account rename only the entries it owns.  ENTRY is judged as
// lstat sees it: a link is replaced in its own directory.
static bool LookupOwnQ(algo::strptr dir, algo::strptr entry) {
    struct stat dst;
    struct stat est;
    bool sticky = stat(Zeroterm(tempstr(dir)), &dst) == 0 && (dst.st_mode & S_ISVTX) != 0
        && (dst.st_uid == geteuid() || dst.st_uid == 0);
    bool entry_own = lstat(Zeroterm(tempstr(entry)), &est) == 0 && (est.st_uid == geteuid() || est.st_uid == 0);
    return (sticky && entry_own) || OwnPathQ(dir);
}

// Return the first directory the kernel looks a name up in while it resolves PATH that lets
// another account replace that name, or an empty path when none does.  The walk resolves PATH
// as the kernel does, from / (a relative PATH from the physical working directory), one name at
// a time, and judges each directory it looks a name up in (LookupOwnQ): every directory on
// PATH, and at every link of a chain, the directories on the way to where that link leads, the
// directories holding the intermediate links included.  An account that writes any of them
// repoints the read at a tree of its own.  A name refused in a sticky directory the walk
// trusts is another account's entry, and the walk returns the entry, so the refusal names the
// entry and never a shared sticky directory such as /tmp.  A walk that meets more than 40 links
// (the kernel's own bound) returns the link it stopped at, and so does a walk that cannot read a
// link's target whole (a race with its removal, an I/O error), which it would otherwise judge as
// an empty target, in the link's own directory.
static tempstr LinkWalkRefusedPath(algo::strptr path) {
    algo::cstring refused;
    algo::cstring cur("/");
    char buf[PATH_MAX];
    algo::cstring rest;
    bool cwd_ok = algo::StartsWithQ(path, "/") || getcwd(buf, sizeof(buf)) != NULL;
    if (!cwd_ok) {
        // a relative PATH judged from / would judge another tree than the read reaches
        refused = ".";
    } else if (!algo::StartsWithQ(path, "/")) {
        rest << buf << "/";
    }
    rest << (cwd_ok ? path : algo::strptr());
    i32 nlink = 0;
    while (ch_N(rest) > 0 && !ch_N(refused)) {
        // the name is copied out before REST, which it points into, is cut
        algo::cstring name(algo::Pathcomp(rest, "/LL"));
        algo::cstring next(algo::Pathcomp(rest, "/LR"));
        rest = next;
        algo::cstring entry;
        entry << (cur == "/" ? algo::strptr() : algo::strptr(cur)) << "/" << name;
        struct stat est;
        bool present = lstat(Zeroterm(tempstr(entry)), &est) == 0;
        if (name == "" || name == ".") {
            // an empty name between two slashes, or ".", names the directory the walk is in
        } else if (name == "..") {
            // UP is copied out of CUR before CUR is assigned: a view into CUR assigned
            // back to it is an alias, which ch_Addary refuses with FatalErrorExit
            algo::cstring upcopy(algo::GetDirName(cur));
            algo::strptr up(upcopy);
            cur = ch_N(up) > 1 && up[ch_N(up) - 1] == '/' ? algo::FirstN(up, ch_N(up) - 1) : up;
            if (ch_N(cur) == 0) {
                cur = "/";
            }
        } else if (!LookupOwnQ(cur, entry)) {
            struct stat dst;
            bool sticky = stat(Zeroterm(tempstr(cur)), &dst) == 0 && (dst.st_mode & S_ISVTX) != 0
                && (dst.st_uid == geteuid() || dst.st_uid == 0);
            refused = sticky ? entry : cur;
        } else if (!present) {
            // the read stops here, and finds no file
            rest = "";
        } else if (S_ISLNK(est.st_mode) && nlink >= 40) {
            refused = entry;
        } else if (S_ISLNK(est.st_mode)) {
            nlink++;
            char lbuf[PATH_MAX];
            ssize_t nread = readlink(Zeroterm(tempstr(entry)), lbuf, sizeof(lbuf));
            if (nread <= 0 || nread >= ssize_t(sizeof(lbuf))) {
                // a target the walk cannot read whole would be judged as another name than the kernel follows
                refused = entry;
            } else {
                algo::strptr target(lbuf, i32(nread));
                if (algo::StartsWithQ(target, "/")) {
                    cur = "/";
                }
                rest = tempstr() << target << "/" << rest;
            }
        } else {
            cur = entry;
        }
    }
    return tempstr(refused);
}

// Return PATH when another account may write where it leads (OwnPathQ), else the first
// directory on the way there, at every link of the chain, that lets another account replace a
// name in it (LinkWalkRefusedPath), else an empty path.
static tempstr PathOrAncestorRefused(algo::strptr path) {
    return OwnPathQ(path) ? LinkWalkRefusedPath(path) : tempstr(path);
}

// Return the first path an instance in DIR is read from that another account may write, or an
// empty path when none is: DIR, DIR/data, DIR/data/atfdb, and each of var.ssim and token.ssim
// that exists there, each with every directory above where it leads (PathOrAncestorRefused).
// Each is judged along the whole chain of links the read follows, so no other account replaces
// a name on the path a file is read by, and the read reads what the test saw.
static tempstr InstanceRefusedPath(algo::strptr dir) {
    tempstr ret;
    tempstr data(algo::DirFileJoin(dir, "data"));
    tempstr atfdb(algo::DirFileJoin(data, "atfdb"));
    tempstr var(algo::DirFileJoin(atfdb, "var.ssim"));
    tempstr token(algo::DirFileJoin(atfdb, "token.ssim"));
    ret = PathOrAncestorRefused(dir);
    if (!ch_N(ret) && algo::DirectoryQ(data)) {
        ret = PathOrAncestorRefused(data);
    }
    if (!ch_N(ret) && algo::DirectoryQ(atfdb)) {
        ret = PathOrAncestorRefused(atfdb);
    }
    if (!ch_N(ret) && algo::FileQ(var)) {
        ret = PathOrAncestorRefused(var);
    }
    if (!ch_N(ret) && algo::FileQ(token)) {
        ret = PathOrAncestorRefused(token);
    }
    return ret;
}

// Tell the operator that PATH, which names an instance, is refused because another account
// may write it, and why with the remedy (PathRefusal).
static void RefusedPathNote(algo::strptr path) {
    prerr("lib_x2cli.instance_refused"
          << Keyval("path", path)
          << Keyval("comment", PathRefusal(path)));
}

// Return the directory of the local instance: INITDIR when not empty, else
// $X2INITDIR, else the path in the temp/x2dir pointer file (written by an interactive
// x2sup -temp and by x2rel -start), else the current directory.  The last case is a
// deployed instance, whose tools run from inside the instance directory.  The client and
// x2cfg both call this, and x2cfg prints from the same var table, so a client and a shell
// find the same instance (unit test lib_x2cli.InstanceLookup).
// The instance's files name the gateway a client sends its token to, so the two cases that
// read the working directory take an instance only when no other account may write a path it is
// read from: the working directory and every directory above it, the pointer file and its
// directory temp/, each with every directory above where it leads, and the instance's directory, its data and data/atfdb directories and its var
// and token files, each with every directory above where it leads (InstanceRefusedPath).  The
// pointer's directory is returned resolved (RealPath), the path the test judged, so a link an
// account repoints after the test changes no read.  The working directory is returned as `.`,
// which names the directory the process holds and no path to it.  An
// instance that fails the test is no instance, and the return is empty; the refusal names
// the path and the chmod that makes it the operator's own.
tempstr lib_x2cli::GetInitdir(algo::strptr initdir) {
    tempstr ret(initdir);
    if (ret == "") {
        char *env = getenv(algo_lib::dev_envvar_X2INITDIR);
        if (env != NULL) {
            ret = env;
        }
    }
    bool implicit = ret == "";
    bool pointer = implicit && algo::FileQ("temp/x2dir");
    // the pointer is read only through directories no other account writes
    tempstr pointer_refused(!pointer ? tempstr() : !OwnPathQ(".") ? tempstr(".") : LinkWalkRefusedPath("."));
    if (pointer && !ch_N(pointer_refused)) {
        // temp and the pointer are judged where they lead, with every directory above, as an
        // instance file is: either may be a link out of the working directory
        pointer_refused = PathOrAncestorRefused("temp");
    }
    if (pointer && !ch_N(pointer_refused)) {
        pointer_refused = PathOrAncestorRefused("temp/x2dir");
    }
    tempstr named(pointer && !ch_N(pointer_refused) ? algo::Trimmed(algo::FileToString("temp/x2dir", algo::FileFlags())) : tempstr());
    tempstr found;
    if (pointer && !ch_N(pointer_refused)) {
        found = RealPath(named);
    } else if (implicit && !pointer) {
        found = ".";
    }
    if (ch_N(named) && !ch_N(found)) {
        pointer_refused = algo::strptr(named);
    }
    tempstr refused(ch_N(pointer_refused) ? pointer_refused : ch_N(found) ? InstanceRefusedPath(found) : tempstr());
    if (implicit && !ch_N(refused)) {
        ret = found;
    }
    // A refused directory says why only when it holds an instance, so any other directory stays quiet.
    if (ch_N(refused) > 0 && (pointer || algo::FileQ("data/atfdb/var.ssim"))) {
        RefusedPathNote(refused);
    }
    return ret;
}

// Return the path of FILE, a file of the instance in directory INITDIR, or an empty path,
// which opens nothing, when INITDIR is empty because no instance was found (GetInitdir).
static algo::tempstr InstanceFile(algo::strptr initdir, algo::strptr file) {
    algo::tempstr ret;
    if (ch_N(initdir) > 0) {
        ret << algo::DirFileJoin(initdir, file);
    }
    return ret;
}

// Load the port vars of the instance in directory INITDIR into the var table: each
// atfdb.var row of INITDIR/data/atfdb/var.ssim, keyed by name, the last duplicate
// winning.  A missing file or an empty INITDIR loads nothing.  An instance that answers also gets the var
// initdir, INITDIR as given, which names the files the instance serves beside its
// ports (x2ui's relay serves video segments under its vod directory).
void lib_x2cli::LoadPortVar(algo::strptr initdir) {
    ind_beg(algo::FileLine_curs, line, InstanceFile(initdir, "data/atfdb/var.ssim")) {
        algo::Tuple tuple;
        if (algo::Tuple_ReadStrptrMaybe(tuple, line) && tuple.head.value == "atfdb.var") {
            algo::strptr name = algo::attr_GetString(tuple, "var");
            if (name != "") {
                lib_x2cli::ind_var_GetOrCreate(name).value = algo::attr_GetString(tuple, "value");
            }
        }
    }ind_end;
    if (lib_x2cli::var_N() > 0) {
        lib_x2cli::ind_var_GetOrCreate("initdir").value = initdir;
    }
}

// Load the tokens of the instance in directory INITDIR into the var table, naming each
// x2token_<user>, so a shell reads them as it reads the ports.  The rows are the
// x2db.token rows of INITDIR/data/atfdb/token.ssim.  A missing file loads nothing.
void lib_x2cli::LoadTokenVar(algo::strptr initdir) {
    ind_beg(algo::FileLine_curs, line, InstanceFile(initdir, "data/atfdb/token.ssim")) {
        algo::Tuple tuple;
        if (algo::Tuple_ReadStrptrMaybe(tuple, line) && tuple.head.value == "x2db.token") {
            algo::strptr user = algo::attr_GetString(tuple, "user");
            if (user != "") {
                lib_x2cli::ind_var_GetOrCreate(tempstr() << "x2token_" << user).value = algo::attr_GetString(tuple, "token");
            }
        }
    }ind_end;
}

// Load the vars of the local instance into the var table afresh, dropping whatever an
// earlier load left: its port vars, and with TOKEN its tokens too.  Each call reads
// the instance's files again.  A client that stays up through a reconnect needs this,
// because the cluster it talks to may be created again under another name, and a
// token lookup that read x2env once would miss the new cluster's tokens.
void lib_x2cli::ReloadLocalVar(bool token) {
    tempstr initdir = lib_x2cli::GetInitdir("");
    lib_x2cli::var_RemoveAll();
    lib_x2cli::LoadPortVar(initdir);
    if (token) {
        lib_x2cli::LoadTokenVar(initdir);
    }
}

// Load the port vars of the local instance into the var table, once.  A run with no
// local instance leaves the table empty, so each call reads the directory again at the
// cost of two failed opens.
void lib_x2cli::LoadLocalPortVar() {
    if (lib_x2cli::var_N() == 0) {
        lib_x2cli::ReloadLocalVar(false);
    }
}
