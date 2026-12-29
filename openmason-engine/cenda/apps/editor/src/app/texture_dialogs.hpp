// What the Texture Editor asks: the size of a new texture, how to export, what to take from another texture, the size of a face's. Each has
// `open`, and `draw` once a frame from the window it belongs to.
#pragma once

#include "app/ui.hpp"
#include "paint/texture_document.hpp"

namespace mason::editor {

class NewTextureDialog {
public:
    void open() { open_ = true, width_ = height_ = 16; }
    void draw();
    std::function<void(int width, int height)> on_create;

private:
    bool open_ = false;
    int width_ = 16, height_ = 16;
};

class ExportTextureDialog {
public:
    void open() { open_ = png_ = true; }
    void draw();
    std::function<void(bool png)> on_export;  // else as an .omt

private:
    bool open_ = false, png_ = true;
};

// Of an .omt that was dropped on an open texture.
class ImportLayersDialog {
public:
    void open(const fs::path& omt) { file_ = omt, open_ = true; }
    void draw();
    std::function<void(const fs::path& omt, bool flattened)> on_import;

private:
    fs::path file_;
    bool open_ = false;
};

class ResizeFaceDialog {
public:
    void open(int face, int width, int height) { face_ = face, width_ = width, height_ = height, open_ = true; }
    void draw();
    std::function<void(int width, int height)> on_resize;

private:
    int face_ = -1, width_ = 16, height_ = 16;
    bool open_ = false;
};

}  // namespace mason::editor
