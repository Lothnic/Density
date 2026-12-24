# Stills through OpenImageIO and LittleCMS (both come with lumencore2), camera RAW through LibRaw, and libjpeg for
# reduced-size decodes. No FFmpeg.
find_package(PkgConfig REQUIRED)
find_package(JPEG REQUIRED)
pkg_check_modules(LATENT_RAW REQUIRED IMPORTED_TARGET libraw_r)
latent_part(photo SOURCES photo.cpp LIBS PkgConfig::LATENT_RAW JPEG::JPEG)
