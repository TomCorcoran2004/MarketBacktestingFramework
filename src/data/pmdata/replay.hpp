#pragma once
#include "sim/core.hpp"
namespace pmdata {
// Sort bounded runs on disk. Readers may be reset without scanning Parquet again.
class Replay {
    struct Storage;
    std::shared_ptr<Storage> storage;

  public:
    Replay();
    void add(sim::Event);
    void finish();
    std::unique_ptr<sim::Cursor> open() const;
    int backwards = 0;
};
} // namespace pmdata
