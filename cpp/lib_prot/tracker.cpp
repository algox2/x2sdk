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
// Source: cpp/lib_prot/tracker.cpp
//
// The notes section of a GitLab release.  The description of an SDK release holds
// a section headed `## Release notes`.  x2sdk writes it with a marker, a
// tracker.Notesmark row in an HTML comment, which says the notes are pending; the
// release-notes skill replaces the marker with the notes; x2sdk -publish reads the
// notes back.  These functions find and replace the section, read and print its marker,
// and link the notes' file paths.

#include "include/algo.h"
#include "include/lib_prot.h"
#include "include/gen/tracker_gen.h"
#include "include/gen/tracker_gen.inl.h"

// Return the heading line that opens the notes section of a release description.
algo::strptr tracker::GetNotesHeading() {
    return "## Release notes";
}

// Read LINE, the next line of a markdown text, and return true when it is a
// level-two heading.  FENCED says whether LINE sits inside a code fence; a line
// that opens or closes a fence flips it.  A `## ` line inside a fence is code and
// ends no section.
static bool Level2HeadingQ(algo::strptr line, bool &fenced) {
    algo::strptr text = algo::Trimmed(line);
    if (algo::StartsWithQ(text, "```") || algo::StartsWithQ(text, "~~~")) {
        fenced = !fenced;
    }
    return !fenced && algo::StartsWithQ(line, "## ");
}

// Return the trimmed body of the notes section of DESCRIPTION, a GitLab release
// description: the lines after the heading (see GetNotesHeading) up to the next
// level-two heading outside a code fence, or the end.  Empty when DESCRIPTION
// holds no such section, or an empty one.
tempstr tracker::GetNotesSection(algo::strptr description) {
    tempstr body;
    bool in = false;
    bool seen = false;
    bool fenced = false;
    ind_beg(algo::Line_curs, line, description) {
        bool heading = Level2HeadingQ(line, fenced);
        if (in && heading) {
            in = false;
        } else if (in) {
            body << line << eol;
        } else if (!seen && algo::TrimmedRight(line) == GetNotesHeading()) {
            in = true;
            seen = true;
        }
    }ind_end;
    return tempstr(algo::Trimmed(body));
}

// Return DESCRIPTION, a GitLab release description, with the body of its notes
// section replaced by BODY.  The text before the section and from the next
// level-two heading outside a code fence on stays as it is.  A DESCRIPTION with no
// notes section gets one at its end.
tempstr tracker::SetNotesSection(algo::strptr description, algo::strptr body) {
    tempstr before;
    tempstr after;
    bool in = false;
    bool seen = false;
    bool fenced = false;
    ind_beg(algo::Line_curs, line, description) {
        bool heading = Level2HeadingQ(line, fenced);
        if (in && heading) {
            in = false;
        }
        if (!seen && algo::TrimmedRight(line) == GetNotesHeading()) {
            in = true;
            seen = true;
        } else if (!seen) {
            before << line << eol;
        } else if (!in) {
            after << line << eol;
        }
    }ind_end;
    tempstr ret;
    ret << algo::TrimmedRight(before);
    ret << (ch_N(ret) > 0 ? "\n\n" : "") << GetNotesHeading() << "\n\n" << algo::Trimmed(body) << "\n";
    if (ch_N(after) > 0) {
        ret << "\n" << algo::TrimmedRight(after) << "\n";
    }
    return ret;
}

// Read the marker of a notes section into MARK, off BODY, the body of the section
// (see GetNotesSection).  Return true when BODY holds one: a line
// `<!-- tracker.Notesmark ... -->`.  A section whose marker is gone holds the
// notes themselves.
// A marker that an older x2sdk wrote, such as `<!-- gitlab.Notesmark
// state:pending ... -->`, stays on the server after the type was renamed.  Read
// under the new name alone, that release would wait for a notes round forever and
// -publish would take the bare comment for the notes.  So the reader takes both
// names, and every new marker carries the new one.
bool tracker::ReadNotesmark(algo::strptr body, tracker::Notesmark &mark) {
    bool ret = false;
    ind_beg(algo::Line_curs, line, body) {
        algo::strptr text = algo::Trimmed(line);
        bool comment = algo::StartsWithQ(text, "<!--") && algo::EndsWithQ(text, "-->");
        algo::strptr inner = comment ? algo::Trimmed(ch_GetRegion(text, 4, ch_N(text) - 7)) : algo::strptr();
        algo::strptr oldtag("gitlab.Notesmark");
        tempstr row(inner);
        if (algo::StartsWithQ(inner, oldtag)) {
            row = tempstr() << "tracker.Notesmark" << algo::RestFrom(inner, oldtag.n_elems);
        }
        if (!ret && algo::StartsWithQ(row, "tracker.Notesmark")) {
            ret = tracker::Notesmark_ReadStrptrMaybe(mark, row);
        }
    }ind_end;
    return ret;
}

// Return the marker line of MARK, the row in an HTML comment, which a GitLab page
// does not show.
tempstr tracker::PrintNotesmark(tracker::Notesmark &mark) {
    tempstr ret;
    ret << "<!-- " << mark << " -->";
    return ret;
}

// Return NOTES with each repository-path link `](/<path>)` turned into
// `](<BASE>/<path>)`; an empty BASE leaves NOTES as they are.  S3 keeps the
// notes with paths in the published source.  A GitHub release links them into its
// own repository at its tag, and the GitLab page into the x2 repository at the
// release's commit; the same path serves both.
tempstr tracker::GetLinkedNotes(algo::strptr notes, algo::strptr base) {
    tempstr ret(notes);
    if (base != "") {
        algo::Replace(ret, "](/", tempstr() << "](" << base << "/");
    }
    return ret;
}

// True when CH can stand inside an address of a repository or an image, as in
// github.com/algox2/x2sdk-staging or ghcr.io/algox2/x2-server.  SLASH says
// whether a slash counts.
static bool AddressCharQ(char ch, bool slash) {
    return algo_lib::IdentCharQ(ch) || ch == '.' || ch == '-' || (slash && ch == '/');
}

// Return the address ADDR, which begins with github.com/ or ghcr.io/, moved from
// the repository FROM_REPO to TO_REPO and from the namespace FROM_GHCR to
// TO_GHCR, or ADDR as it is when it names neither.  An address names FROM_REPO
// when its first two path parts are FROM_REPO; the parts after stay.  GitHub reads
// an owner and a name in any case, and a clone address may end the name in .git.
// An image address is in FROM_GHCR when all of it but its last part is FROM_GHCR.
static tempstr GetMovedAddress(algo::strptr addr, algo::strptr from_repo, algo::strptr to_repo, algo::strptr from_ghcr, algo::strptr to_ghcr) {
    algo::strptr path = algo::ch_RestFrom(addr, ch_N(algo::strptr("github.com/")));
    tempstr repo(tempstr() << algo::Pathcomp(path, "/LL") << "/" << algo::Pathcomp(path, "/LR/LL"));
    algo::strptr bare = algo::EndsWithQ(repo, ".git") ? algo::ch_FirstN(repo, ch_N(repo) - 4) : algo::strptr(repo);
    bool github = algo::StartsWithQ(addr, "github.com/") && algo::StrEqual(bare, from_repo, false);
    bool ghcr = algo::StartsWithQ(addr, "ghcr.io/") && algo::Pathcomp(addr, "/RL") == from_ghcr;
    tempstr ret;
    if (github) {
        ret << "github.com/" << to_repo << algo::ch_RestFrom(path, ch_N(repo));
    } else if (ghcr) {
        ret << to_ghcr << "/" << algo::Pathcomp(addr, "/RR");
    } else {
        ret << addr;
    }
    return ret;
}

// Return NOTES with each address github.com/<FROM_REPO> turned into one of
// TO_REPO, and each image address <FROM_GHCR>/<image> turned into
// <TO_GHCR>/<image>.  S3 keeps one text, and a release also goes to the private
// repository algox2/x2sdk-staging, whose readers can pull an image only from
// their own namespace, so each page moves the addresses into its own repository.
// An address is compared whole: ghcr.io/algox2/x2sdk-staging/x2sdk is no address
// in ghcr.io/algox2.
tempstr tracker::GetRepoNotes(algo::strptr notes, algo::strptr from_repo, algo::strptr to_repo, algo::strptr from_ghcr, algo::strptr to_ghcr) {
    tempstr ret;
    i64 at = 0;
    while (at < ch_N(notes)) {
        algo::strptr rest = algo::ch_RestFrom(notes, at);
        bool start = (at == 0 || !AddressCharQ(notes[at - 1], false))
            && (algo::StartsWithQ(rest, "github.com/") || algo::StartsWithQ(rest, "ghcr.io/"));
        i64 end = at + 1;
        if (start) {
            while (end < ch_N(notes) && AddressCharQ(notes[end], true)) {
                end++;
            }
            // a period that ends a sentence ends no address
            while (notes[end - 1] == '.') {
                end--;
            }
            ret << GetMovedAddress(algo::ch_GetRegion(notes, at, end - at), from_repo, to_repo, from_ghcr, to_ghcr);
        } else {
            ret << notes[at];
        }
        at = end;
    }
    return ret;
}
