#pragma once

#define mkAssetFile(file)                                                                \
    {                                                                                    \
        VS_##file##_ASSET, VS_##file##_SIZE                                              \
    }
#define mkHfoPair(file) mkAssetFile(file##_HF1), mkAssetFile(file##_HF0)
