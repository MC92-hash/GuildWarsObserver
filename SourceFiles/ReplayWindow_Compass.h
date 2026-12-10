#pragma once
// GW's compass ground and the DAT helpers behind it (ReplayWindow_Compass.cpp). The replay's compass
// and the live window's compass share them; the drawing itself is ReplayWindow::DrawCompass.
#include "AtexReader.h"
#include "CompassMapData.h"

#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class DATManager;

struct CompassGround
{
    bool tried = false;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    int w = 0, h = 0;          // the baked image, in compass texels
    int pad = 0;               // texels of margin round the map (the image's (0, 0) is local texel (-pad, -pad))
    float minX = 0.f, maxY = 0.f;
    std::string source;        // what it was made of, for the report
    // A map with no compass art of its own: the live window rebakes the ground from the map's top-down
    // render once the map has been ready for a moment (BakeLiveCompassGroundFromMap); the 9153 image
    // stands until then and stays outside the map. The replay keeps the 9153 image.
    bool fromMap = false;
    bool mapTried = false;
    int readyFrames = 0;
    std::vector<uint32_t> base;
};

// A DAT texture by file id, decoded to B, G, R, A rows (the decoder's own order).
bool CompassDatImage(DATManager* dat, const std::unordered_map<int, std::vector<int>>* index, uint32_t fileId, DatTexture& out);
// The map's compass record (its own image, its world-map rectangle), or null for a map with neither.
const CompassMapData::Map* CompassMapRecord(int mapId);
// The compass's ground for the whole map plus a margin of 50 texels (4800 units), as CompassMap fills it:
// texel (tx, ty) local to the map's top-left corner, 96 units each.
bool BakeCompassGround(DATManager* dat, const std::unordered_map<int, std::vector<int>>* index, int mapId, float minX, float minY,
                       float maxX, float maxY, std::vector<uint32_t>& bgra, int& w, int& h, int& pad, std::string& source);
