#pragma once
#include "store.hpp"
namespace dl {
// Use names from independent frames only to nominate a tag for corroboration.
// A database record still needs a current profile, a replay needs its badge.
optional<SeenPlayer> matchEvidence(const Query&,const vector<SeenPlayer>&);
optional<SeenPlayer> spellingHint(const Query&,const vector<SeenPlayer>&,bool hasBadge);
}
