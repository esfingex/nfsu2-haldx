// SPDX-License-Identifier: MIT
#include "soundtrack_catalog.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

namespace nfsu2 {
namespace {

constexpr SoundtrackCategory FE = SoundtrackCategory::Frontend;
constexpr SoundtrackCategory IG = SoundtrackCategory::Ingame;

const std::vector<SoundtrackTrack>& catalog() {
    static const std::vector<SoundtrackTrack> tracks = {
        {0, "Riders on the Storm (Fredwreck Remix)", "Snoop Dogg feat. The Doors",
         "Need for Speed Underground 2 Exclusive", FE},
        {1, "I Need Speed", "Capone", "Need for Speed Underground 2 Exclusive", FE},
        {2, "I Do", "Chingy", "PowerBallin'", FE},
        {3, "That'z My Name", "Sly Boogy", "Mistaken Identity", FE},
        {4, "LAX", "Xzibit", "Weapons of Mass Destruction", FE},
        {5, "Lean Back", "Terror Squad", "True Story", FE},
        {6, "Switch/Twitch", "Fluke", "Puppy", IG},
        {7, "Rush Hour", "Christopher Lawrence", "All or Nothing", IG},
        {8, "Rocket Ride (Soulwax Remix)", "Felix Da Housecat",
         "Devin Dazzle & the Neon Fever", IG},
        {9, "Hard EBM", "Sin", "Errare Digital EST", IG},
        {10, "Mind Killer (Jagz Kooner Remix)", "FREELAND", "Now & Them", IG},
        {11, "Nothing But You (Cirrus Remix)", "Paul Van Dyk", "Reflections", IG},
        {12, "E-Ville", "Sonic Animation", "Reality By Deception", IG},
        {13, "The Death & Resurrection Show", "Killing Joke", "Killing Joke", IG},
        {14, "Give it All", "Rise Against", "Siren Song of the Counter Culture", IG},
        {15, "Scavenger", "Killradio", "Raised on Whipped Cream", IG},
        {16, "Notice of Eviction", "The Bronx", "The Bronx", IG},
        {17, "No W", "Ministry", "Houses of the Molé", IG},
        {18, "In My Head", "Queens of the Stone Age", "Lullabies to Paralyze", IG},
        {19, "Determined", "Mudvayne", "", IG},
        {20, "I Am Weightless", "Septembre", "Rule 3: Conceal Your Intentions", IG},
        {21, "Crashing Foreign Cars", "Helmet", "Size Matters", IG},
        {22, "Back on a Mission", "Cirrus", "Back on a Mission", IG},
        {23, "Black Betty", "SpiderBait", "Tonight Alright", IG},
        {24, "Nobody", "Skindred", "Babylon", IG},
        {25, "Skeptic", "Snapcase", "Bright Flashes", IG},
        {26, "The Celebration Song", "Unwritten Law", "The Way", IG},
    };
    return tracks;
}

char foldLatin1(uint32_t cp) {
    if (cp >= 0xC0 && cp <= 0xC5)
        return 'a';
    if (cp == 0xC7)
        return 'c';
    if (cp >= 0xC8 && cp <= 0xCB)
        return 'e';
    if (cp >= 0xCC && cp <= 0xCF)
        return 'i';
    if (cp == 0xD1)
        return 'n';
    if (cp >= 0xD2 && cp <= 0xD6)
        return 'o';
    if (cp >= 0xD9 && cp <= 0xDC)
        return 'u';
    if (cp == 0xDD || cp == 0xFF)
        return 'y';
    if (cp >= 0xE0 && cp <= 0xE5)
        return 'a';
    if (cp == 0xE7)
        return 'c';
    if (cp >= 0xE8 && cp <= 0xEB)
        return 'e';
    if (cp >= 0xEC && cp <= 0xEF)
        return 'i';
    if (cp == 0xF1)
        return 'n';
    if (cp >= 0xF2 && cp <= 0xF6)
        return 'o';
    if (cp >= 0xF9 && cp <= 0xFC)
        return 'u';
    if (cp == 0xFD || cp == 0xFF)
        return 'y';
    return 0;
}

std::string normalizeText(const std::string& input) {
    std::string out;
    for (size_t i = 0; i < input.size();) {
        const unsigned char c = static_cast<unsigned char>(input[i]);
        if (c == '&') {
            out += " and ";
            ++i;
            continue;
        }
        if (c == '\'' || c == 0x92) {
            ++i;
            continue;
        }
        if (c < 0x80) {
            if (std::isalnum(c))
                out.push_back(static_cast<char>(std::tolower(c)));
            else
                out.push_back(' ');
            ++i;
            continue;
        }
        if (c == 0xC3 && i + 1 < input.size()) {
            const uint32_t cp = (uint32_t(c & 0x1f) << 6) |
                                uint32_t(static_cast<unsigned char>(input[i + 1]) & 0x3f);
            const char folded = foldLatin1(cp);
            out.push_back(folded ? folded : ' ');
            i += 2;
            continue;
        }
        if (c == 0xE2 && i + 2 < input.size()) {
            // U+2019 right single quote (and similar punctuation) -> ignore/apostrophe.
            out.push_back(' ');
            i += 3;
            continue;
        }
        ++i;
    }
    return out;
}

std::vector<std::string> tokenize(const std::string& text) {
    std::vector<std::string> tokens;
    std::string current;
    for (char c : text) {
        if (c == ' ') {
            if (!current.empty()) {
                tokens.push_back(current);
                current.clear();
            }
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty())
        tokens.push_back(current);
    return tokens;
}

std::vector<std::string> tokensOf(const std::string& input) {
    return tokenize(normalizeText(input));
}

bool containsPhrase(const std::vector<std::string>& haystack,
                    const std::vector<std::string>& needle) {
    if (needle.empty() || needle.size() > haystack.size())
        return false;
    for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (haystack[i + j] != needle[j]) {
                match = false;
                break;
            }
        }
        if (match)
            return true;
    }
    return false;
}

int titleMatchScore(const std::vector<std::string>& query,
                    const std::vector<std::string>& title) {
    if (query.empty() || title.empty())
        return 0;
    if (containsPhrase(query, title))
        return 100;
    if (containsPhrase(title, query) &&
        (query.size() >= 2 || (query.size() == 1 && query[0].size() >= 4)))
        return 80;
    std::unordered_set<std::string> querySet(query.begin(), query.end());
    int matched = 0;
    for (const auto& token : title) {
        if (querySet.count(token))
            ++matched;
    }
    const int needed = std::max(2, int(std::ceil(title.size() * 0.6)));
    if (matched >= needed)
        return 60 + std::min(matched, 8);
    return 0;
}

int fieldScore(const std::vector<std::string>& query,
               const std::vector<std::string>& field) {
    if (query.empty() || field.empty())
        return 0;
    if (containsPhrase(query, field))
        return 50;
    if (containsPhrase(field, query) &&
        (query.size() >= 2 || (query.size() == 1 && query[0].size() >= 4)))
        return 40;
    return 0;
}

struct Query {
    std::vector<std::string> tokens;
    int weight = 1;
    bool name = false;
};

std::string filenameStem(const std::string& path) {
    return std::filesystem::path(path).stem().string();
}

} // namespace

const std::vector<SoundtrackTrack>& soundtrackTracks() {
    return catalog();
}

const SoundtrackTrack* matchSoundtrackTrack(const FlacMetadata& metadata,
                                            const std::string& path) {
    std::vector<Query> queries;
    auto add = [&](const std::string& text, int weight, bool name) {
        auto tokens = tokensOf(text);
        if (!tokens.empty())
            queries.push_back({std::move(tokens), weight, name});
    };
    add(metadata.title, 2, true);
    add(metadata.artist, 1, false);
    add(metadata.album, 1, false);
    add(filenameStem(path), 2, true);

    const auto& tracks = catalog();
    int bestIndex = -1;
    int bestScore = 0;
    bool bestValid = false;
    bool tie = false;
    for (const auto& track : tracks) {
        const auto title = tokensOf(track.title);
        const auto artist = tokensOf(track.artist);
        const auto album = tokensOf(track.album);
        int score = 0;
        bool titleStrong = false;
        bool artistStrong = false;
        for (const auto& query : queries) {
            const int titleScore = titleMatchScore(query.tokens, title);
            const int artistScore = fieldScore(query.tokens, artist);
            const int albumScore = fieldScore(query.tokens, album);
            if (titleScore >= 60)
                titleStrong = true;
            if (artistScore >= 40)
                artistStrong = true;
            score += query.weight * (titleScore + artistScore + albumScore);
        }
        const bool uniqueArtist = [&] {
            int count = 0;
            for (const auto& other : tracks)
                if (tokensOf(other.artist) == artist)
                    ++count;
            return count == 1;
        }();
        const bool valid = titleStrong || (artistStrong && uniqueArtist);
        if (!valid)
            continue;
        if (score > bestScore) {
            bestScore = score;
            bestIndex = track.index;
            bestValid = true;
            tie = false;
        } else if (score == bestScore) {
            tie = true;
        }
    }
    if (!bestValid || tie || bestIndex < 0 || bestIndex >= int(tracks.size()))
        return nullptr;
    return &tracks[size_t(bestIndex)];
}

} // namespace nfsu2
