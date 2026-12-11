#pragma once

struct AtlasButton
{
    int fdi = 0;
    int width = 0;
    int height = 0;

    // at image pixels
    MR::Vector2i uv;
    MR::Vector2i uvSize;

    // to [0,1]
    ImVec2 uv1;
    ImVec2 uv2;

    void fitToTexture( size_t imageWidth, size_t imageHeight )
    {
        if ( imageWidth != 0 && imageHeight != 0 )
        {
            uv1 = { uv.x / float( imageWidth ), 1 - uv.y / float( imageHeight ) };
            uv2 = { uv1.x + uvSize.x / float( imageWidth ), uv1.y - uvSize.y / float( imageHeight ) };
        }
    }

    MLHELPERS_REFLECTED ( (fdi) (width) (height) (uv) (uvSize) )
};
