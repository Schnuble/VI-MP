// Included by vimp.cpp after the CreatePed registry. Never borrow the player or
// publish these actors. Each creation ticket has at most one edit in flight.
namespace osync {

struct ScriptOutfit {
    Ped ped{};
    std::string resource;
    uint64_t nextRead = 0, nextRefs = 0, nextBuild = 0;
    int state = 0;  // 0 idle, 1 in progress, 2 done, -1 failed
    outfit::Refs base;  // the original asset, before individual edits change the capture
    LocalRefs refs{};
    outfit::Refs restoring;
    Loose batch{};
    outfit::AppliedCheck check{};
    bool trimmed = false;
};
std::map<int, ScriptOutfit> g_scriptOutfits;  // creation ticket, never the reusable script slot

void resetScriptOutfits() { g_scriptOutfits.clear(); }

void forgetScriptOutfit(Ped ped) {
    for (auto it = g_scriptOutfits.begin(); it != g_scriptOutfits.end(); ++it) {
        if (it->second.ped != ped) continue;
        g_scriptOutfits.erase(it);
        return;
    }
}

int scriptTicket(Ped ped, const std::string& res) {
    const int ticket = g_scriptPeds.ticketOf(ped, res);
    return ticket && ped != pedread::local_ped() && entity_view::exists(ped) ? ticket : 0;
}

bool scriptBodyReady(Ped ped) {
    return on() && pedOrdersOk(ped) && hasClothes(ped);
}

const char* scriptOutfit(Ped ped, const std::string& res, ScriptOutfit*& out) {
    const int ticket = scriptTicket(ped, res);
    if (!ticket) return "not your local ped";
    if (!scriptBodyReady(ped)) return "no clothing component";
    auto& job = g_scriptOutfits[ticket];
    if (job.state == 1) return "busy";
    job.ped = ped;
    job.resource = res;
    out = &job;
    return nullptr;
}

int pedOutfitState(Ped ped, const std::string& res) {
    const int ticket = scriptTicket(ped, res);
    if (!ticket) return -1;
    auto it = g_scriptOutfits.find(ticket);
    return it == g_scriptOutfits.end() ? 0 : it->second.state;
}

const char* rememberBase(ScriptOutfit& job) {
    if (!job.base.empty()) return nullptr;
    const auto build = ::vimp::gamehost::runtime_info().game_build_stamp();
    if (build != 1794606036u) return "unsupported build";
    outfit::Refs refs;
    if (!captureRefs(job.ped, refs)) return "capture failed";
    if (refs.empty()) return "no outfit refs";
    if (outfit::refsToken(build, modelKeyOf(job.ped), refs).empty()) return "invalid outfit refs";
    job.base = std::move(refs);
    return nullptr;
}

// An outfit built from scratch in the game's pool loses layers without a slot on some
// ambient models. Load only the difference over the actor's base, including after a rebuild.
// Prepare every key before asking for the first change.
const char* planPieces(ScriptOutfit& job, const outfit::List& want, const outfit::List& worn, uint64_t now) {
    if (!g_body || !ometa::pieceReady() || !vimp::gamehost::has_native({ometa::kWearNative})) return "not available";
    const auto changes = outfit::difference(want, worn);
    Loose batch;
    batch.owner = job.ped;
    batch.started = now;
    // stepLoose walks the vector backwards.
    for (auto it = changes.rbegin(); it != changes.rend(); ++it) {
        Loose::Piece piece;
        piece.hash = it->hash;
        if (!ometa::anyPieceKey(job.ped, it->hash, outfit::piecePack(it->variant), nSlot(it->hash) != 0, piece.key))
            return "unknown item";
        batch.pieces.push_back(piece);
    }
    allow("script ped", changes, now);
    batch.total = batch.pieces.size();
    job.batch = std::move(batch);
    if (changes.empty()) job.check.start(now);
    return nullptr;
}

const char* setPedOutfit(Ped ped, const std::string& res, const std::vector<uint32_t>& items,
                         const std::vector<uint32_t>& variants, bool exact) {
    ScriptOutfit* job;
    if (auto why = scriptOutfit(ped, res, job)) return why;
    if (exact && !vimp::gamehost::has_native({ometa::kTakeOffNative})) return "not available";
    outfit::List worn, want;
    if (!wears(ped, worn)) return "capture failed";
    for (size_t i = 0; i < items.size(); ++i) want.push_back({items[i], variants.empty() ? 0u : variants[i], 0});
    rememberBase(*job);  // actors with no restorable asset can still wear individual pieces
    if (auto why = planPieces(*job, want, worn, GetTickCount64())) return why;
    job->check.wanted = std::move(want);
    job->check.exact = exact;
    job->state = 1;
    return nullptr;
}

const char* setPedOutfitPiece(Ped ped, const std::string& res, uint32_t hash, uint32_t variant, bool remove) {
    if (!remove) return setPedOutfit(ped, res, {hash}, {variant}, false);
    ScriptOutfit* job;
    if (auto why = scriptOutfit(ped, res, job)) return why;
    if (!vimp::gamehost::has_native({ometa::kTakeOffNative})) return "not available";
    outfit::List worn;
    if (!wears(ped, worn)) return "capture failed";
    unsigned matches = 0;
    for (const auto& item : worn) if (item.hash == hash) ++matches;
    if (matches != 1) return "expected one worn item";
    rememberBase(*job);
    if (!removeLocalPiece(ped, hash)) return "remove failed";
    job->check.removed = hash;
    job->check.start(GetTickCount64());
    job->state = 1;
    return nullptr;
}

const char* readPedOutfit(Ped ped, const std::string& res, outfit::Snapshot& rows) {
    ScriptOutfit* job;
    if (auto why = scriptOutfit(ped, res, job)) return why;
    const auto now = GetTickCount64();
    if (now < job->nextRead) return "busy";
    job->nextRead = now + 100;
    outfit::List worn;
    if (!wears(ped, worn)) return "capture failed";
    for (const auto& item : worn) rows.push_back({item.hash, item.variant, g_body ? nSlot(item.hash) : 0u});
    return nullptr;
}

const char* capturePedOutfitRefs(Ped ped, const std::string& res, std::string& token) {
    ScriptOutfit* job;
    if (auto why = scriptOutfit(ped, res, job)) return why;
    const auto now = GetTickCount64();
    if (now < job->nextRefs) return "busy";
    job->nextRefs = now + 100;
    if (auto why = rememberBase(*job)) return why;
    token = outfit::refsToken(::vimp::gamehost::runtime_info().game_build_stamp(), modelKeyOf(ped), job->base);
    return token.empty() ? "invalid outfit refs" : nullptr;
}

const char* wearPedOutfitRefs(Ped ped, const std::string& res, const std::string& token) {
    ScriptOutfit* job;
    if (auto why = scriptOutfit(ped, res, job)) return why;
    const uint32_t build = ::vimp::gamehost::runtime_info().game_build_stamp();
    if (build != 1794606036u) return "unsupported build";
    const uint64_t model = modelKeyOf(ped);
    if (!model) return "model not ready";
    outfit::Refs refs;
    if (auto why = outfit::refsFromToken(token, build, model, refs)) return why;
    if (auto why = requestRefs(ped, refs, job->refs)) return why;
    job->restoring = std::move(refs);
    job->state = 1;
    return nullptr;
}

const char* rebuildPedOutfit(Ped ped, const std::string& res) {
    ScriptOutfit* job;
    if (auto why = scriptOutfit(ped, res, job)) return why;
    const auto now = GetTickCount64();
    if (now < job->nextBuild) return "busy";
    job->nextBuild = now + 1000;
    if (!vimp::gamehost::has_native({ometa::kTakeOffNative})) return "not available";
    if (auto why = rememberBase(*job)) return why;
    outfit::List worn;
    if (!wears(ped, worn) || worn.empty()) return "capture failed";
    if (auto why = requestRefs(ped, job->base, job->refs)) return why;
    job->check.wanted = std::move(worn);
    job->check.exact = true;
    job->state = 1;
    return nullptr;
}

int stepScriptOutfit(ScriptOutfit& job, uint64_t now) {
    const Ped p = job.ped;
    auto& check = job.check;
    if (job.refs.state == 1) {
        stepLocalRefs(p, now, job.refs, "script ped");
        if (job.refs.state != 2) return job.refs.state;
        // APPLY queues the asset. A capture in this frame still sees the previous
        // clothes, so a rebuild would calculate an empty difference and lose the edits.
        check.start(now);
        return 1;
    }
    if (job.refs.state == 2) {
        if (now < check.due) return 1;
        outfit::List base;
        if (!wears(p, base) || base.empty()) return check.observed(now, nullptr);
        job.refs = {};
        if (!job.restoring.empty()) {
            job.base = std::move(job.restoring);
            return 2;
        }
        if (auto why = planPieces(job, check.wanted, base, now)) {
            logf("outfit: script ped: could not restore the edits: %s", why);
            return -1;
        }
    }
    if (!job.batch.pieces.empty()) {
        stepLoose(job.batch, p, "script ped", now);
        if (!job.batch.pieces.empty()) return 1;
        check.start(now);
    }
    if (now < check.due) return 1;
    outfit::List worn;
    if (!wears(p, worn)) return check.observed(now, nullptr);
    // Trim only after all desired pieces have landed. Never remove by hash if that
    // would also hit a wanted variant or if the hash is ambiguous.
    if (check.exact && !job.trimmed && outfit::difference(check.wanted, worn).empty()) {
        const auto extra = outfit::difference(worn, check.wanted);
        for (const auto& it : extra) {
            unsigned count = 0;
            for (const auto& x : worn) if (x.hash == it.hash) ++count;
            if (count != 1) return -1;
        }
        for (const auto& it : extra) if (!removeLocalPiece(p, it.hash)) return -1;
        job.trimmed = true;
        if (!extra.empty()) {
            check.start(now);
            return 1;
        }
    }
    return check.observed(now, &worn);
}

void stepScriptOutfits(uint64_t now) {
    for (auto& [ticket, job] : g_scriptOutfits) {
        if (job.state != 1) continue;
        job.state = scriptTicket(job.ped, job.resource) == ticket && scriptBodyReady(job.ped)
            ? stepScriptOutfit(job, now) : -1;
        if (job.state == 1) continue;
        job.batch.clear();
        job.check = {};
        job.refs = {};
        job.restoring = {};
        job.trimmed = false;
    }
}

}  // namespace osync
