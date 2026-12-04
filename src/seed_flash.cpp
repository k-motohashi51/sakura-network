#include "seed_store.hpp"
#include "site_config.hpp"
#include "credential_store.hpp"
#include "arduino/lib/EEPROM/utility/r_flash_api_rx600.h"

namespace {
constexpr uint32_t seedBase = DF_ADDRESS + 32768 - seedFlash::capacity;
constexpr uint32_t credentialBase = seedBase - credentialFlash::capacity;
constexpr uint32_t siteBase = credentialBase - siteFlash::capacity;
static_assert(siteBase >= DF_ADDRESS && siteBase % DF_ERASE_BLOCK_SIZE == 0 &&
              credentialBase % DF_ERASE_BLOCK_SIZE == 0 && seedBase % DF_ERASE_BLOCK_SIZE == 0 &&
              credentialFlash::block == DF_ERASE_BLOCK_SIZE,
              "Independent data flash erase regions");

bool initialized;
seedFlash::Word readWord(uint32_t base, unsigned size, unsigned offset, uint16_t &word)
{
    if (!initialized || offset >= size || offset % 2) return seedFlash::Word::error;
    const int used = flash_datarom_blankcheck(base + offset);
    if (used < 0) return seedFlash::Word::error;
    if (!used) return seedFlash::Word::blank;
    word = *reinterpret_cast<volatile const uint16_t *>(base + offset);
    return seedFlash::Word::written;
}
bool writeWord(uint32_t base, unsigned size, unsigned offset, uint16_t word)
{
    return initialized && offset < size && offset % 2 == 0 &&
           flash_datarom_WriteData(base + offset, &word, sizeof word) == FLASH_SUCCESS;
}
bool eraseBlock(uint32_t base, unsigned size, unsigned offset)
{
    return initialized && offset < size && offset % DF_ERASE_BLOCK_SIZE == 0 &&
           flash_datarom_EraseBlock(base + offset) == FLASH_SUCCESS;
}
}

namespace seedFlash {
bool init() { initialized = flash_Initialize() == FLASH_SUCCESS; return initialized; }
Word read(unsigned offset, uint16_t &word) { return readWord(seedBase, capacity, offset, word); }
bool write(unsigned offset, uint16_t word) { return writeWord(seedBase, capacity, offset, word); }
bool erase(unsigned offset) { return eraseBlock(seedBase, capacity, offset); }
}

namespace credentialFlash {
Word read(unsigned offset, uint16_t &word) { return readWord(credentialBase, capacity, offset, word); }
bool write(unsigned offset, uint16_t word) { return writeWord(credentialBase, capacity, offset, word); }
bool erase(unsigned offset) { return eraseBlock(credentialBase, capacity, offset); }
}

namespace siteFlash {
Word read(unsigned offset, uint16_t &word) { return readWord(siteBase, capacity, offset, word); }
bool write(unsigned offset, uint16_t word) { return writeWord(siteBase, capacity, offset, word); }
bool erase(unsigned offset) { return eraseBlock(siteBase, capacity, offset); }
}
