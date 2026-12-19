// src/grammarpath.h
#pragma once

#include <QString>

// Where the anyeditqt grammar corpus is. In order: $PYBENCHIDEQT_GRAMMARS,
// Resources/grammars.json beside the executable (what the build and the
// packaged app both provide), then the copy in the fetched anyeditqt source
// tree, which only exists on the machine that built it. Empty if none.
QString findGrammarCorpus();
