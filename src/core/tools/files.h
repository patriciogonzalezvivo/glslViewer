#pragma once

#include <string>
#include <vector>

enum FileType {
    FRAG_SHADER     = 0,
    VERT_SHADER     = 1,
    IMAGE           = 2,
    GEOMETRY        = 3,
    CUBEMAP         = 4,
    GLSL_DEPENDENCY = 5,
    IMAGE_BUMPMAP   = 6
};

struct WatchFile {
    std::string path;
    FileType    type;
    int         lastChange;
    bool        vFlip;      // Use for textures to know if they should be flipped or not
    std::string name;       // GEOMETRY only: model name/prefix to load it under ("" = derived from the filename).
                            // Lets the same file be loaded several times (`model,<name>,load,<path>`).
};

typedef std::vector<WatchFile> WatchFileList;