pkg_check_modules(ZSTD REQUIRED IMPORTED_TARGET libzstd)
latent_part(negativefile SOURCES negativefile.cpp disk.cpp LIBS PkgConfig::ZSTD)
