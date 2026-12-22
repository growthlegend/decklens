#pragma once
#include "store.hpp"

namespace dl {
struct SyncReport {int requests=0,skipped=0;size_t observations=0;};
using SyncFetch=std::function<string(const string&)>;
SyncReport syncPlayers(PlayerStore&,const Options&,const SyncFetch&,const std::function<void()>& pace);
}
