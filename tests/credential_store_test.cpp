#include "credential_store.hpp"
#include "site_config.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
using credentials::Status;
std::array<int, credentialFlash::capacity / 2> media;
std::array<int, siteFlash::capacity / 2> siteMedia;
int remaining = -1;
bool powered()
{
    if (!remaining) return false;
    if (remaining > 0) --remaining;
    return true;
}
constexpr char sample[] = "0012:4126 2b2f3d!";
}

namespace {
using Word = seedFlash::Word;
template <class Media> Word readWord(Media &storage, unsigned offset, uint16_t &word)
{
    assert(offset % 2 == 0);
    int value = storage.at(offset / 2);
    if (value < 0) return Word::blank;
    word = static_cast<uint16_t>(value);
    return Word::written;
}
template <class Media> bool writeWord(Media &storage, unsigned offset, uint16_t word)
{
    if (!powered()) return false;
    auto &value = storage.at(offset / 2);
    assert(value == -1);
    value = word;
    return true;
}
template <class Media> bool eraseBlock(Media &storage, unsigned offset)
{
    constexpr auto block = credentialFlash::block;
    if (!powered()) return false;
    assert(offset % block == 0 && offset / 2 + block / 2 <= storage.size());
    std::fill_n(storage.begin() + offset / 2, block / 2, -1);
    return true;
}
}

namespace credentialFlash {
Word read(unsigned offset, uint16_t &word) { return readWord(media, offset, word); }
bool write(unsigned offset, uint16_t word) { return writeWord(media, offset, word); }
bool erase(unsigned offset) { return eraseBlock(media, offset); }
}
namespace siteFlash {
Word read(unsigned offset, uint16_t &word) { return readWord(siteMedia, offset, word); }
bool write(unsigned offset, uint16_t word) { return writeWord(siteMedia, offset, word); }
bool erase(unsigned offset) { return eraseBlock(siteMedia, offset); }
}

int main()
{
    portal::Form form = {"A+B", "10.1.2.3"};
    char actual[1536], expected[1536];
    assert(portal::encodeSubmission(form, sample, expected, sizeof expected));
    media.fill(-1);
    siteMedia.fill(-1);
    assert(site::load() == site::Status::empty && !*site::host());
    assert(!credentials::save(sample));
    siteMedia.back() = 0;
    auto foreignSite = siteMedia;
    assert(site::load() == site::Status::occupied && !*site::host());
    assert(!strcmp(site::clear(), "SITE FAIL storage") && siteMedia == foreignSite);
    siteMedia.fill(-1);
    auto blankSite = siteMedia;
    for (auto bad : {"", ",", "x", "https://a,", "a@b,", "a:443,", "a,example.org/path", "a,,-b",
                     "host-.,", "a,,b..c", "a,,b,c,d,e", "a,,", "a,alias,ntp,"}) {
        assert(!strcmp(site::save(bad), "SITE FAIL input") && siteMedia == blankSite);
    }
    assert(!strcmp(site::save((std::string(64, 'a') + ",").c_str()), "SITE FAIL input"));
    constexpr char spec[] = "Portal.example.org,alias.example.org,ntp1.example.org,ntp2.example.org";
    for (unsigned cut = 0; cut <= siteMedia.size(); ++cut) {
        siteMedia = blankSite;
        remaining = cut;
        bool saved = !strcmp(site::save(spec), "SITE saved");
        remaining = -1;
        auto state = site::load();
        if (!saved) {
            assert((state == site::Status::incomplete || state == site::Status::empty) && !*site::host());
            assert(!strcmp(site::clear(), "SITE empty"));
            assert(!strcmp(site::save(spec), "SITE saved"));
        }
        assert(!strcmp(site::host(), "portal.example.org") && !strcmp(site::redirectAlias(), "alias.example.org"));
        assert(!strcmp(site::ntp(1), "ntp2.example.org") && !*site::ntp(2));
    }
    auto originalSite = siteMedia;
    for (unsigned cut = 0; cut < siteFlash::capacity / credentialFlash::block; ++cut) {
        siteMedia = originalSite;
        remaining = cut;
        site::clear();
        remaining = -1;
        site::load();
        if (cut) assert(!*site::host());
        assert(!strcmp(site::clear(), "SITE empty"));
    }
    assert(!strcmp(site::save("second.example.org,"), "SITE saved"));
    auto otherSite = siteMedia;
    assert(!*site::ntp(0) && !*site::redirectAlias());
    siteMedia = originalSite;
    site::load();
    media.back() = 0;
    auto foreign = media;
    assert(credentials::inspect() == Status::occupied);
    assert(!credentials::save(sample) && !credentials::clear() && foreign == media);
    media.fill(-1);
    auto blank = media;
    assert(!credentials::save("0006:GG 00!") && media == blank);
    for (unsigned cut = 0; cut <= media.size(); ++cut) {
        media = blank;
        remaining = cut;
        bool saved = credentials::save(sample);
        remaining = -1; // Reboot with exactly the bytes that reached flash.
        Status state = credentials::inspect();
        if (!saved) {
            assert(state == Status::incomplete || state == Status::empty);
            assert(!credentials::encode(form, actual, sizeof actual));
            assert(credentials::clear() && credentials::save(sample));
        }
        assert(credentials::encode(form, actual, sizeof actual) && !strcmp(actual, expected));
    }
    auto complete = media;
    assert(!strcmp(site::clear(), "SITE FAIL credentials") && siteMedia == originalSite);
    siteMedia = otherSite;
    site::load();
    assert(credentials::inspect() == Status::incomplete && !credentials::encode(form, actual, sizeof actual));
    siteMedia = blankSite;
    site::load();
    assert(credentials::inspect() == Status::incomplete && !credentials::encode(form, actual, sizeof actual));
    assert(!strcmp(site::save("second.example.org,"), "SITE FAIL credentials"));
    siteMedia = originalSite;
    site::load();
    assert(!credentials::save(sample) && complete == media);
    media.back() ^= 1;
    assert(credentials::inspect() == Status::incomplete && !credentials::encode(form, actual, sizeof actual));
    for (unsigned cut = 0; cut < credentialFlash::capacity / credentialFlash::block; ++cut) {
        media = complete;
        remaining = cut;
        credentials::clear();
        remaining = -1;
        if (cut) assert(!credentials::encode(form, actual, sizeof actual));
        assert(credentials::clear() && credentials::inspect() == Status::empty);
        assert(std::all_of(media.begin() + credentialFlash::block / 2, media.end(), [](int w){return w == -1;}));
    }
    std::string full = "0642:" + std::string(128, 'f') + " " + std::string(512, 'a') + "!";
    assert(full.size() + 1 == portal::frameCapacity);
    assert(credentials::save(full.c_str()) && credentials::encode(form, actual, sizeof actual));
    puts("PASS: site configuration, hostname binding, foreign flash, interrupted enrollment and erasure");
}
