// The picture of the Model workspace, as tools see it: its camera, its gizmo, and what is marked in it; and pictures of things no window shows.
#pragma once

#include "model/held_items.hpp"
#include "view/gizmo.hpp"

#include "omformat/image.hpp"

namespace mason::editor::agent {

struct PreviewPicture;  // view_previews.hpp

class ViewDesk {
public:
    virtual ~ViewDesk() = default;
    using Image = cenda::omformat::RgbaImage;

    // ---- The model in front. Looking at it is no change of it. Without a camera nothing is open, and only `size` may be asked for.
    virtual Camera* camera() = 0;
    virtual std::array<int, 2> size() = 0;  // of the picture in pixels, as it was shown last
    virtual Gizmo& gizmo() = 0;
    virtual bool shows_gizmo() = 0;
    virtual void show_gizmo(bool on) = 0;
    virtual bool gizmo_follows_choice() = 0;  // it comes and goes with what is chosen, until somebody says otherwise
    virtual bool busy() = 0;                  // somebody holds it, or a tool
    virtual mdd_buffer* marks() = 0;          // shapes over the model, whichever it is, as long as their style says
    virtual Image picture() = 0;              // as it is now, whatever is in front on screen

    // ---- Previews
    virtual HeldItems* held_items() = 0;  // null: there is no game
    virtual Image picture(const PreviewPicture& p) = 0;
};

}  // namespace mason::editor::agent
