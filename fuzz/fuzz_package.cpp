// Fuzz target: project packages (.qdmovie and the other Draft documents): the archive, then the whole load.
#include "fuzz_common.h"
#include "qd/project/Package.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    qdfuzz::quiet();
    const std::string path = qdfuzz::writeTemp(d, n, ".qdmovie");
    (void)qd::ZipArchive::read(path);
    (void)qd::loadPackage(path);
    return 0;
}
