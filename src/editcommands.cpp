// src/editcommands.cpp
#include "editcommands.h"

#include <QHash>
#include <QRegularExpression>
#include <QStringList>
#include <algorithm>
#include <climits>
#include <string>
#include <vector>

#include "acedqt/editorwidget.h"
#include "aced/document.h"
#include "aced/undo.h"

using acedqt::EditorWidget;

namespace editcmd {

namespace {

// The corpus's grammars hold tokenizers, not comment syntax, so this is kept
// by hand: ace's own lineCommentStart for each mode, for the modes worth it.
const QHash<QString, QString> &markers() {
    static const QHash<QString, QString> m = [] {
        QHash<QString, QString> h;
        const auto put = [&h](const char *marker, std::initializer_list<const char *> modes) {
            for (const char *mode : modes) h.insert(QString::fromLatin1(mode), QString::fromLatin1(marker));
        };
        put("#", {"python", "sh", "yaml", "toml", "ruby", "perl", "r", "makefile", "dockerfile",
                  "powershell", "gitignore", "nginx", "apache_conf", "terraform", "properties",
                  "julia", "nim", "elixir", "crystal", "tcl", "coffee", "gdscript", "puppet",
                  "raku", "graphqlschema", "nix", "zeek", "robot", "text"});
        put("!", {"cisco_ios", "cisco_ios_xr", "cisco_nxos", "cisco_asa", "cisco_ace"});
        put(";", {"ini", "lisp", "clojure", "scheme", "assembly_x86", "autohotkey"});
        put("//", {"c_cpp", "javascript", "typescript", "jsx", "tsx", "java", "golang", "rust",
                   "csharp", "swift", "kotlin", "scala", "dart", "groovy", "php", "scss", "less",
                   "json5", "objectivec", "protobuf", "glsl", "zig", "odin", "haxe", "d", "vala",
                   "verilog", "hjson", "prisma", "qml", "gdshader", "scad", "actionscript",
                   "apex", "smithy"});
        put("--", {"sql", "mysql", "pgsql", "mariadb", "plsql", "sqlserver", "redshift", "lua",
                   "haskell", "elm", "ada", "vhdl", "partiql", "prql", "pig", "eiffel"});
        put("%", {"latex", "tex", "matlab", "erlang", "prolog", "logtalk"});
        put("'", {"vbscript"});
        return h;
    }();
    return m;
}

int indentOf(const std::string &line) {
    int i = 0;
    while (i < int(line.size()) && (line[i] == ' ' || line[i] == '\t')) ++i;
    return i;
}

bool blank(const std::string &line) { return indentOf(line) == int(line.size()); }

// The rows a command acts on: the selection's, less a last row the selection
// only touches at column 0.
void targetRows(const EditorWidget *ed, int *first, int *last) {
    if (!ed->hasSelection()) {
        *first = *last = ed->cursor().row;
        return;
    }
    const aced::Range s = ed->selection();
    *first = s.start.row;
    *last = s.end.row;
    if (*last > *first && s.end.column == 0) --*last;
}

}  // namespace

QString lineCommentFor(const QString &mode) { return markers().value(mode); }

bool toggleComment(EditorWidget *ed, const QString &markerText) {
    if (!ed || ed->isReadOnly() || markerText.isEmpty()) return false;
    aced::Document *doc = ed->document();
    const std::string marker = markerText.toStdString();
    int first, last;
    targetRows(ed, &first, &last);

    bool any = false, allCommented = true;
    int minIndent = INT_MAX;
    for (int r = first; r <= last; ++r) {
        const std::string line = doc->line(r);
        if (blank(line)) continue;
        any = true;
        const int ind = indentOf(line);
        minIndent = std::min(minIndent, ind);
        if (line.compare(ind, marker.size(), marker) != 0) allCommented = false;
    }
    if (!any) return false;

    // How each row's columns move, to carry the caret and selection across.
    struct Change {
        int at = -1;     // byte column of the edit, -1 for none
        int delta = 0;   // + inserted, - removed
    };
    std::vector<Change> changes(last - first + 1);
    const bool hadSelection = ed->hasSelection();
    const aced::Range sel = ed->selection();
    const aced::Position caret = ed->cursor();

    ed->undo()->mark();
    for (int r = first; r <= last; ++r) {
        const std::string line = doc->line(r);
        if (blank(line)) continue;
        Change &c = changes[r - first];
        if (allCommented) {
            const int at = indentOf(line);
            int len = int(marker.size());
            if (at + len < int(line.size()) && line[at + len] == ' ') ++len;
            doc->remove({{r, at}, {r, at + len}});
            c = {at, -len};
        } else {
            const std::string ins = marker + " ";
            doc->insert({r, minIndent}, ins);
            c = {minIndent, int(ins.size())};
        }
    }
    ed->undo()->mark();

    const auto moved = [&](aced::Position p) {
        if (p.row < first || p.row > last) return p;
        const Change &c = changes[p.row - first];
        if (c.at < 0) return p;
        if (c.delta > 0) {
            if (p.column >= c.at) p.column += c.delta;
        } else if (p.column > c.at) {
            p.column = std::max(c.at, p.column + c.delta);
        }
        return p;
    };
    if (hadSelection) {
        // Keep the selection's direction: the caret end is where it was.
        const bool caretAtEnd = caret == sel.end;
        const aced::Position a = moved(sel.start), b = moved(sel.end);
        ed->setSelection(caretAtEnd ? aced::Range{a, b} : aced::Range{b, a});
    } else {
        ed->setCursor(moved(caret));
    }
    ed->setModified(true);
    ed->viewport()->update();
    return true;
}

bool duplicate(EditorWidget *ed) {
    if (!ed || ed->isReadOnly()) return false;
    aced::Document *doc = ed->document();
    ed->undo()->mark();
    if (ed->hasSelection()) {
        const aced::Range s = ed->selection();
        const std::string text = doc->textInRange(s);
        doc->insert(s.end, text);
        // The copy starts where the original ended.
        const aced::Position copyEnd = doc->offsetToPosition(doc->positionToOffset(s.end) + int(text.size()));
        ed->undo()->mark();
        ed->setSelection({s.end, copyEnd});
    } else {
        const aced::Position c = ed->cursor();
        const std::string line = doc->line(c.row);
        doc->insert({c.row, int(line.size())}, "\n" + line);
        ed->undo()->mark();
        ed->setCursor({c.row + 1, c.column});
    }
    ed->setModified(true);
    ed->ensureCursorVisible();
    ed->viewport()->update();
    return true;
}

bool parseLineSpec(const QString &spec, int *row, int *column) {
    static const QRegularExpression re(QStringLiteral("^\\s*(\\d+)\\s*(?:[:,]\\s*(\\d+)\\s*)?$"));
    const auto m = re.match(spec);
    if (!m.hasMatch()) return false;
    bool ok = false;
    const int line = m.captured(1).toInt(&ok);
    if (!ok) return false;  // too many digits for an int
    const int col = m.captured(2).isEmpty() ? 1 : m.captured(2).toInt();
    *row = std::max(0, line - 1);
    *column = std::max(0, col - 1);
    return true;
}

}  // namespace editcmd
