#include "seed_store.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>

namespace {
using Seed = std::array<uint8_t, seedStore::seedSize>;
using Status = seedStore::Status;

struct Media {
    std::array<int, seedFlash::capacity / 2> words;
    Media() { words.fill(-1); } // Erased words have no readable value on the RX63N.
};

Media flash;
int mutationsLeft = -1;
bool powerAvailable()
{
    if (mutationsLeft == 0) return false;
    if (mutationsLeft > 0) --mutationsLeft;
    return true;
}
}

namespace seedFlash {
Word read(unsigned offset, uint16_t &word)
{
    const int value = flash.words.at(offset / 2);
    if (value < 0) return Word::blank;
    word = static_cast<uint16_t>(value);
    return Word::written;
}
bool write(unsigned offset, uint16_t word)
{
    if (!powerAvailable()) return false;
    int &target = flash.words.at(offset / 2);
    assert(target == -1);
    target = word;
    return true;
}
bool erase(unsigned offset)
{
    assert(offset >= 32 && offset % 32 == 0 && offset + 32 <= capacity);
    if (!powerAvailable()) return false;
    std::fill_n(flash.words.begin() + offset / 2, 16, -1);
    return true;
}
}

int main()
{
    Seed initial{}, first{}, second{}, third{};
    for (unsigned i = 0; i < initial.size(); ++i) initial[i] = static_cast<uint8_t>(i + 1);
    uint32_t generation = 0;
    for (int cut = 0; cut <= 50; ++cut) {
        flash = Media{};
        mutationsLeft = cut;
        const Status result = seedStore::provision(initial.data());
        mutationsLeft = -1;
        if (result != Status::ready) assert(seedStore::provision(initial.data()) == Status::ready);
        assert(seedStore::advance(first.data(), generation) == Status::ready && generation == 2);
    }

    const Media afterFirst = flash;
    assert(seedStore::advance(second.data(), generation) == Status::ready && generation == 3);
    assert(seedStore::advance(third.data(), generation) == Status::ready && generation == 4);
    assert(first != second && first != third && second != third);

    for (int cut = 0; cut <= 34; ++cut) {
        flash = afterFirst;
        mutationsLeft = cut;
        Seed output{};
        generation = 0;
        const Status result = seedStore::advance(output.data(), generation);
        mutationsLeft = -1;
        if (result == Status::ready) assert(output == second && generation == 3);
        else assert(output == Seed{} && generation == 0);

        const Media snapshot = flash;
        assert(seedStore::provision(initial.data()) == Status::occupied);
        assert(flash.words == snapshot.words);
        assert(seedStore::advance(output.data(), generation) == Status::ready);
        if (result == Status::ready) assert(output == third && generation == 4);
        else assert(output == second && generation == 3);
    }

    flash = Media{};
    flash.words.back() = 0x1234;
    const Media unrelated = flash;
    assert(seedStore::provision(initial.data()) == Status::occupied);
    assert(flash.words == unrelated.words);
    std::puts("PASS: seed journal enrollment, interrupted writes, independent boot seeds and occupied flash");
}
