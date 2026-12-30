#include "script/op_batch.hpp"

#include "value.hpp"  // the UI runtime's: numbers as Java writes them

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <set>

namespace mason::editor::script {

namespace {

[[noreturn]] void wrong(const std::string& why) { throw std::invalid_argument(why); }
std::string quoted(std::string_view key) { return "\"" + std::string(key) + "\""; }

// ---- Reading fields. Batches have been written for the Java editor, so what it took for a number, a text or a flag is one here.

std::string as_text(const Value& v) {
    if (const std::string* const s = v.string()) return *s;
    if (const bool* const b = v.boolean()) return *b ? "true" : "false";
    if (v.is_integer()) return std::to_string(v.as_integer(0));
    return v.is_number() ? ui::java_text(v.as_number(0)) : std::string();
}
Text text_or_none(const Value& op, std::string_view key) { return op[key].is_null() ? std::nullopt : Text(as_text(op[key])); }

int as_int(const Value& v) {
    if (v.is_integer()) return static_cast<int>(static_cast<std::uint32_t>(v.as_integer(0)));
    const double n = v.as_number(0);
    return std::isnan(n) ? 0 : static_cast<int>(std::clamp(n, static_cast<double>(std::numeric_limits<int>::min()), static_cast<double>(std::numeric_limits<int>::max())));
}
int to_int(double n) { return as_int(Value(n)); }

int loose_int(const Value& v, int fallback) {
    if (const bool* const b = v.boolean()) return *b ? 1 : 0;
    if (const std::string* const s = v.string()) {
        const std::string digits = trimmed(*s);
        int n = 0;
        const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), n);
        return error == std::errc() && end == digits.data() + digits.size() ? n : fallback;
    }
    return v.is_number() ? as_int(v) : fallback;
}

bool loose_flag(const Value& op, std::string_view key, bool fallback) {
    const Value& v = op[key];
    if (const bool* const b = v.boolean()) return *b;
    if (const std::string* const s = v.string()) return trimmed(*s) == "true" ? true : trimmed(*s) == "false" ? false : fallback;
    return v.is_number() ? v.as_number(0) != 0 : fallback;
}

std::string need_text(const Value& op, std::string_view key) {
    const std::string* const s = op[key].string();
    if (!s || blank(*s)) wrong("missing required string field " + quoted(key));
    return *s;
}
Text text(const Value& op, std::string_view key) {
    const std::string* const s = op[key].string();
    return s && !blank(*s) ? Text(*s) : std::nullopt;
}
double need_number(const Value& op, std::string_view key) {
    if (!op[key].is_number()) wrong("missing required number field " + quoted(key));
    return op[key].as_number(0);
}
float need_float(const Value& op, std::string_view key) { return static_cast<float>(need_number(op, key)); }
int need_int(const Value& op, std::string_view key) { return to_int(need_number(op, key)); }
Number maybe_float(const Value& op, std::string_view key) { return op[key].is_number() ? Number(static_cast<float>(op[key].as_number(0))) : std::nullopt; }
Flag maybe_flag(const Value& op, std::string_view key) { return op[key].boolean() ? Flag(*op[key].boolean()) : std::nullopt; }
bool need_flag(const Value& op, std::string_view key) {
    if (!op[key].boolean()) wrong("missing required boolean field " + quoted(key));
    return *op[key].boolean();
}

Ints ints_of(const Value& v, std::string_view what) {
    if (!v.array()) wrong(quoted(what) + " must be an array of integers");
    Ints out;
    for (const Value& n : *v.array()) {
        if (!n.is_number()) wrong(std::string(what) + "[" + std::to_string(out.size()) + "] is not a number");
        out.push_back(as_int(n));
    }
    return out;
}
Ints need_ints(const Value& op, std::string_view key) { return ints_of(op[key], key); }
std::optional<Ints> maybe_ints(const Value& op, std::string_view key) { return op[key].is_null() ? std::nullopt : std::optional(ints_of(op[key], key)); }

std::vector<float> need_floats(const Value& op, std::string_view key) {
    if (!op[key].array()) wrong(quoted(key) + " must be an array of numbers");
    std::vector<float> out;
    for (const Value& n : *op[key].array()) {
        if (!n.is_number()) wrong(std::string(key) + "[" + std::to_string(out.size()) + "] is not a number");
        out.push_back(static_cast<float>(n.as_number(0)));
    }
    return out;
}
std::optional<std::vector<float>> maybe_floats(const Value& op, std::string_view key) { return op[key].is_null() ? std::nullopt : std::optional(need_floats(op, key)); }

Vector maybe_vector(const Value& op, std::string_view key) {
    const Array* const a = op[key].array();
    if (!a || a->size() < 3) return std::nullopt;
    return Vec3{static_cast<float>((*a)[0].as_number(0)), static_cast<float>((*a)[1].as_number(0)), static_cast<float>((*a)[2].as_number(0))};
}
Vec3 need_vector(const Value& op, std::string_view key) { return maybe_vector(op, key).value_or(Vec3{}); }

std::vector<std::string> texts(const Value& v) {
    std::vector<std::string> out;
    if (const Array* const a = v.array()) {
        for (const Value& t : *a) {
            if (t.string() && !blank(*t.string())) out.push_back(*t.string());
        }
    }
    return out;
}

paint::Point point(const Value& op, std::string_view key) {
    const Ints at = need_ints(op, key);
    return {at.at(0), at.at(1)};
}

// ---- Checking them. A field that is null is there

bool all_numbers(const Value& v, std::size_t count) { return v.array() && v.array()->size() == count && std::ranges::all_of(*v.array(), &Value::is_number); }

void vector_shape(const Value& v, std::string_view key) {
    if (!all_numbers(v, 3)) wrong(quoted(key) + " must be a [x,y,z] number array");
}
void check_vectors(const Value& op, std::initializer_list<std::string_view> optional) {
    for (const std::string_view key : optional) {
        if (!op[key].is_null()) vector_shape(op[key], key);
    }
}
void check_need_vector(const Value& op, std::string_view key) {
    if (!op.find(key)) wrong("missing required [x,y,z] field " + quoted(key));
    vector_shape(op[key], key);
}
void check_pair(const Value& op, std::string_view key) {
    if (op[key].is_null()) wrong("missing required [a,b] field " + quoted(key));
    if (!all_numbers(op[key], 2)) wrong(quoted(key) + " must be a 2-int array");
}
void check_color(const Value& op, bool required) {
    constexpr std::string_view key = "color";
    if (op[key].is_null()) {
        if (required) wrong("missing required [r,g,b,a] field " + quoted(key));
        return;
    }
    const Array* const a = op[key].array();
    if (!a || a->size() != 4) wrong(quoted(key) + " must be [r,g,b,a] with values 0..255");
    for (const Value& c : *a) {
        if (!c.is_number() || as_int(c) < 0 || as_int(c) > 255) wrong(quoted(key) + " components must be 0..255");
    }
}
void check_rect(const Value& op, bool required) {
    const Value* const v = op.find("rect");
    if (!v && !required) return;
    if (!v || !v->array() || v->array()->size() != 4) wrong("rect must be [x,y,w,h]");
}
void check_list(const Value& op, std::string_view key, const char* of) {
    if (!op[key].array() || op[key].array()->empty()) wrong("missing required " + std::string(of) + " array field " + quoted(key));
}
void check_pixels(const Value& op) {
    const Array* const a = op["pixels"].array();
    if (!a || a->empty() || a->size() % 6 != 0) wrong("pixels must be a flat [x,y,r,g,b,a, ...] array, 6 ints per pixel");
}
void check_faces(const Value& op) {
    const Value& f = op["faces"];
    if (f.is_null()) wrong("faces is required: an index array, {\"facing\":\"+y\"}, or {\"ref\":\"name\"}");
    if (f.array() || (f.object() && (f.find("indices") || f.find("facing") || f.find("ref")))) return;
    wrong("faces must be an index array, {\"indices\":[...]}, {\"facing\":\"+y\"} or {\"ref\":\"name\"}");
}
void check_part_faces(const Value& op) {
    need_text(op, "part");
    check_faces(op);
}
void check_part_face(const Value& op) {
    need_text(op, "part");
    need_number(op, "face");
}

Ints faces(Commands& on, const Value& op, const Refs& refs) {
    const Value& f = op["faces"];
    const Text part = text_or_none(op, "part");
    if (f.array()) return ints_of(f, "faces");
    if (f.find("indices")) return ints_of(f["indices"], "faces.indices");
    if (f.find("facing")) {
        const std::string direction = as_text(f["facing"]);
        Ints out = on.model.facing(part, direction);
        if (out.empty()) {
            throw CommandError("No faces of '" + part.value_or("null") + "' face " + direction,
                               "faces match when their normal is within " + std::to_string(kFacingDegrees) + "° of the direction");
        }
        return out;
    }
    const std::string name = as_text(f["ref"]);
    const auto known = refs.find(name);
    if (known == refs.end()) throw CommandError("faces ref '" + name + "' is not bound", "bind it with \"as\":\"" + name + "\" on an earlier extrude/inset op");
    const auto& [owner, made] = known->second;
    if (owner && part && *owner != *part) throw CommandError("faces ref '" + name + "' belongs to part '" + *owner + "', not '" + *part + "'");
    if (made.empty()) throw CommandError("faces ref '" + name + "' is empty");
    return made;
}

// ---- The ops --------------------------------------------------------------------------------------------------------------------

using Made = std::optional<Ints>;
constexpr Made nothing = std::nullopt;

const Op kOps[] = {
    {"create_part",
     [](const Value& op) {
         need_text(op, "shape");
         need_text(op, "name");
         check_vectors(op, {"size", "position", "rotation"});
     },
     [](Commands& on, const Value& op, const Refs&) {
         on.model.create(need_text(op, "shape"), need_text(op, "name"), maybe_vector(op, "size"), maybe_vector(op, "position"), maybe_vector(op, "rotation"), text(op, "parent"));
         return nothing;
     }},
    {"duplicate_part",
     [](const Value& op) {
         need_text(op, "part");
         need_text(op, "name");
         check_vectors(op, {"offset"});
     },
     [](Commands& on, const Value& op, const Refs&) { return on.model.duplicate(need_text(op, "part"), need_text(op, "name"), maybe_vector(op, "offset")), nothing; }},
    {"mirror_part",
     [](const Value& op) {
         need_text(op, "part");
         const std::string axis = need_text(op, "axis");
         if (axis.size() != 1 || !std::string_view("xyzXYZ").contains(axis[0])) wrong("axis must be \"x\", \"y\" or \"z\", got '" + axis + "'");
     },
     [](Commands& on, const Value& op, const Refs&) { return on.model.mirror(need_text(op, "part"), need_text(op, "axis")[0], text(op, "name")), nothing; }},
    {"remove_part", [](const Value& op) { need_text(op, "part"); }, [](Commands& on, const Value& op, const Refs&) { return on.model.remove(need_text(op, "part")), nothing; }},
    {"rename_part",
     [](const Value& op) {
         need_text(op, "part");
         need_text(op, "name");
     },
     [](Commands& on, const Value& op, const Refs&) { return on.model.rename(need_text(op, "part"), need_text(op, "name")), nothing; }},
    {"set_parent", [](const Value& op) { need_text(op, "part"); },
     [](Commands& on, const Value& op, const Refs&) { return on.model.attach(need_text(op, "part"), text(op, "parent")), nothing; }},
    {"set_visibility",
     [](const Value& op) {
         need_text(op, "part");
         need_flag(op, "visible");
     },
     [](Commands& on, const Value& op, const Refs&) { return on.model.show(need_text(op, "part"), need_flag(op, "visible")), nothing; }},
    {"set_transform",
     [](const Value& op) {
         need_text(op, "part");
         check_vectors(op, {"origin", "position", "rotation", "scale"});
     },
     [](Commands& on, const Value& op, const Refs&) {
         on.model.place(need_text(op, "part"), maybe_vector(op, "origin"), maybe_vector(op, "position"), maybe_vector(op, "rotation"), maybe_vector(op, "scale"));
         return nothing;
     }},
    {"translate",
     [](const Value& op) {
         need_text(op, "part");
         check_need_vector(op, "delta");
     },
     [](Commands& on, const Value& op, const Refs&) { return on.model.move(need_text(op, "part"), need_vector(op, "delta")), nothing; }},
    {"rotate",
     [](const Value& op) {
         need_text(op, "part");
         check_need_vector(op, "delta");
     },
     [](Commands& on, const Value& op, const Refs&) { return on.model.turn(need_text(op, "part"), need_vector(op, "delta")), nothing; }},
    {"scale",
     [](const Value& op) {
         need_text(op, "part");
         check_need_vector(op, "factors");
     },
     [](Commands& on, const Value& op, const Refs&) { return on.model.scale(need_text(op, "part"), need_vector(op, "factors")), nothing; }},
    {"extrude_faces",
     [](const Value& op) {
         check_part_faces(op);
         need_number(op, "offset");
     },
     [](Commands& on, const Value& op, const Refs& refs) { return Made(on.model.extrude(need_text(op, "part"), faces(on, op, refs), need_float(op, "offset"))); }},
    {"inset_faces",
     [](const Value& op) {
         check_part_faces(op);
         need_number(op, "amount");
     },
     [](Commands& on, const Value& op, const Refs& refs) { return Made(on.model.inset(need_text(op, "part"), faces(on, op, refs), need_float(op, "amount"))); }},
    {"scale_faces",
     [](const Value& op) {
         check_part_faces(op);
         need_number(op, "factor");
         check_vectors(op, {"pivot"});
     },
     [](Commands& on, const Value& op, const Refs& refs) {
         on.model.scale_faces(need_text(op, "part"), faces(on, op, refs), need_float(op, "factor"), maybe_vector(op, "pivot"));
         return nothing;
     }},
    {"delete_faces", check_part_faces, [](Commands& on, const Value& op, const Refs& refs) { return on.model.delete_faces(need_text(op, "part"), faces(on, op, refs)), nothing; }},
    {"subdivide_edge",
     [](const Value& op) {
         need_text(op, "part");
         need_number(op, "v_a");
         need_number(op, "v_b");
         if (const double t = need_number(op, "t"); !(t > 0.0 && t < 1.0)) wrong("t must be strictly between 0 and 1, got " + ui::java_text(t));
     },
     [](Commands& on, const Value& op, const Refs&) {
         on.model.subdivide(need_text(op, "part"), need_int(op, "v_a"), need_int(op, "v_b"), need_float(op, "t"));
         return nothing;
     }},
    {"move_vertices",
     [](const Value& op) {
         need_text(op, "part");
         check_list(op, "vertices", "int");
         check_need_vector(op, "xyz");
     },
     [](Commands& on, const Value& op, const Refs&) {
         on.model.move_vertices(need_text(op, "part"), need_ints(op, "vertices"), need_vector(op, "xyz"), loose_flag(op, "absolute", false));
         return nothing;
     }},
    {"set_vertex",
     [](const Value& op) {
         need_text(op, "part");
         need_number(op, "index");
         check_need_vector(op, "position");
     },
     [](Commands& on, const Value& op, const Refs&) { return on.model.move_vertices(need_text(op, "part"), {need_int(op, "index")}, need_vector(op, "position"), true), nothing; }},
    {"set_geometry",
     [](const Value& op) {
         need_text(op, "part");
         check_list(op, "vertices", "number");
         check_list(op, "indices", "int");
     },
     [](Commands& on, const Value& op, const Refs&) {
         on.model.replace_geometry(need_text(op, "part"), need_floats(op, "vertices"), need_ints(op, "indices"), maybe_floats(op, "tex_coords"), maybe_ints(op, "triangle_to_face_id"));
         return nothing;
     }},
    {"define_material",
     [](const Value& op) {
         need_text(op, "name");
         if (const Value* const tint = op.find("tint"); tint && (!tint->array() || tint->array()->size() != 4)) wrong("tint must be [r,g,b,a] with values 0..255");
     },
     [](Commands& on, const Value& op, const Refs&) {
         on.model.define_material(need_text(op, "name"), maybe_ints(op, "tint"), loose_flag(op, "emissive", false), text(op, "layer"));
         return nothing;
     }},
    {"set_face_material",
     [](const Value& op) {
         check_part_faces(op);
         need_text(op, "material");
     },
     [](Commands& on, const Value& op, const Refs& refs) { return on.model.give_material(need_text(op, "part"), faces(on, op, refs), need_text(op, "material")), nothing; }},
    {"anim_clip", [](const Value& op) { need_text(op, "name"); },
     [](Commands& on, const Value& op, const Refs&) {
         on.anim.create(need_text(op, "name"), maybe_float(op, "duration"), maybe_float(op, "fps"), maybe_flag(op, "loop"));
         return nothing;
     }},
    {"anim_key",
     [](const Value& op) {
         need_text(op, "part");
         need_number(op, "time");
         check_vectors(op, {"position", "rotation", "scale"});
     },
     [](Commands& on, const Value& op, const Refs&) {
         on.anim.key(text(op, "clip"), need_text(op, "part"), need_float(op, "time"), maybe_vector(op, "position"), maybe_vector(op, "rotation"), maybe_vector(op, "scale"),
                     text(op, "easing"));
         return nothing;
     }},
    {"anim_layer",
     [](const Value& op) {
         if (const Value* const mask = op.find("mask"); mask && !mask->array()) wrong("mask must be an array of part names");
     },
     [](Commands& on, const Value& op, const Refs&) {
         const Number priority = maybe_float(op, "priority");
         on.anim.layer(text(op, "clip"), text(op, "type"), op.find("mask") ? std::optional(texts(op["mask"])) : std::nullopt, maybe_float(op, "fade_in"),
                       maybe_float(op, "fade_out"), priority ? Whole(to_int(*priority)) : std::nullopt);
         return nothing;
     }},
    {"anim_save", [](const Value& op) { need_text(op, "path"); }, [](Commands& on, const Value& op, const Refs&) { return on.anim.save(text(op, "clip"), need_text(op, "path")), nothing; }},
    {"texture_create",
     [](const Value& op) {
         check_part_faces(op);
         check_pair(op, "size");
         check_color(op, false);
     },
     [](Commands& on, const Value& op, const Refs& refs) {
         const paint::Point size = point(op, "size");
         on.textures.create(need_text(op, "part"), faces(on, op, refs), size.x, size.y, maybe_ints(op, "color"), text(op, "name"));
         return nothing;
     }},
    {"texture_set_pixels",
     [](const Value& op) {
         check_part_face(op);
         check_pixels(op);
     },
     [](Commands& on, const Value& op, const Refs&) { return on.textures.set_pixels(need_text(op, "part"), need_int(op, "face"), need_ints(op, "pixels")), nothing; }},
    {"texture_fill",
     [](const Value& op) {
         check_part_face(op);
         check_color(op, true);
         check_rect(op, false);
     },
     [](Commands& on, const Value& op, const Refs&) {
         on.textures.fill(need_text(op, "part"), need_int(op, "face"), maybe_ints(op, "rect"), need_ints(op, "color"));
         return nothing;
     }},
    {"texture_rect",
     [](const Value& op) {
         check_part_face(op);
         check_rect(op, true);
         check_color(op, true);
     },
     [](Commands& on, const Value& op, const Refs&) {
         on.textures.rect(need_text(op, "part"), need_int(op, "face"), need_ints(op, "rect"), need_ints(op, "color"), loose_flag(op, "filled", false));
         return nothing;
     }},
    {"texture_line",
     [](const Value& op) {
         check_part_face(op);
         check_pair(op, "from");
         check_pair(op, "to");
         check_color(op, true);
     },
     [](Commands& on, const Value& op, const Refs&) {
         on.textures.line(need_text(op, "part"), need_int(op, "face"), point(op, "from"), point(op, "to"), need_ints(op, "color"));
         return nothing;
     }},
    {"texture_flood",
     [](const Value& op) {
         check_part_face(op);
         check_pair(op, "at");
         check_color(op, true);
     },
     [](Commands& on, const Value& op, const Refs&) { return on.textures.flood(need_text(op, "part"), need_int(op, "face"), point(op, "at"), need_ints(op, "color")), nothing; }},
    {"texture_noise",
     [](const Value& op) {
         check_part_face(op);
         need_text(op, "generator");
     },
     [](Commands& on, const Value& op, const Refs&) { return on.textures.noise(need_text(op, "part"), need_int(op, "face"), noise_of(op)), nothing; }},
    {"texture_resize",
     [](const Value& op) {
         check_part_face(op);
         check_pair(op, "size");
     },
     [](Commands& on, const Value& op, const Refs&) {
         const paint::Point size = point(op, "size");
         on.textures.resize(need_text(op, "part"), need_int(op, "face"), size.x, size.y);
         return nothing;
     }},
    {"canvas_set_pixels", check_pixels, [](Commands& on, const Value& op, const Refs&) { return on.canvas.set_pixels(need_ints(op, "pixels")), nothing; }},
    {"canvas_fill",
     [](const Value& op) {
         check_color(op, true);
         check_rect(op, false);
     },
     [](Commands& on, const Value& op, const Refs&) { return on.canvas.fill(maybe_ints(op, "rect"), need_ints(op, "color")), nothing; }},
    {"canvas_rect",
     [](const Value& op) {
         check_rect(op, true);
         check_color(op, true);
     },
     [](Commands& on, const Value& op, const Refs&) { return on.canvas.rect(need_ints(op, "rect"), need_ints(op, "color"), loose_flag(op, "filled", false)), nothing; }},
    {"canvas_line",
     [](const Value& op) {
         check_pair(op, "from");
         check_pair(op, "to");
         check_color(op, true);
     },
     [](Commands& on, const Value& op, const Refs&) { return on.canvas.line(point(op, "from"), point(op, "to"), need_ints(op, "color")), nothing; }},
    {"canvas_flood",
     [](const Value& op) {
         check_pair(op, "at");
         check_color(op, true);
     },
     [](Commands& on, const Value& op, const Refs&) { return on.canvas.flood(point(op, "at"), need_ints(op, "color")), nothing; }},
    {"canvas_noise", [](const Value& op) { need_text(op, "generator"); }, [](Commands& on, const Value& op, const Refs&) { return on.canvas.noise(noise_of(op)), nothing; }},
    {"canvas_add_layer", [](const Value& op) { need_text(op, "name"); }, [](Commands& on, const Value& op, const Refs&) { return on.canvas.add_layer(need_text(op, "name")), nothing; }},
    {"canvas_remove_layer", [](const Value& op) { need_number(op, "index"); },
     [](Commands& on, const Value& op, const Refs&) { return on.canvas.remove_layer(need_int(op, "index")), nothing; }},
    {"canvas_set_layer", [](const Value& op) { need_number(op, "index"); },
     [](Commands& on, const Value& op, const Refs&) {
         on.canvas.set_layer(need_int(op, "index"), maybe_flag(op, "active"), maybe_flag(op, "visible"), text(op, "name"), maybe_float(op, "opacity"));
         return nothing;
     }},
    {"canvas_ellipse",
     [](const Value& op) {
         check_rect(op, true);
         check_color(op, true);
     },
     [](Commands& on, const Value& op, const Refs&) { return on.canvas.ellipse(need_ints(op, "rect"), need_ints(op, "color"), loose_flag(op, "filled", true)), nothing; }},
    {"canvas_outline", [](const Value& op) { check_color(op, false); },
     [](Commands& on, const Value& op, const Refs&) { return on.canvas.outline(loose_flag(op, "inside", false), maybe_ints(op, "color")), nothing; }},
    {"canvas_paint_grid",
     [](const Value& op) {
         if (!op["rows"].array() || op["rows"].array()->empty()) wrong("rows must be a non-empty array of strings");
         if (!op["legend"].object()) wrong("legend must be an object {glyph: color}");
     },
     [](Commands& on, const Value& op, const Refs&) {
         std::vector<std::pair<std::string, std::string>> legend;
         for (const auto& [glyph, color] : *op["legend"].object()) legend.emplace_back(glyph, as_text(color));
         on.canvas.paint_grid(texts(op["rows"]), legend, {to_int(maybe_float(op, "x").value_or(0)), to_int(maybe_float(op, "y").value_or(0))}, loose_flag(op, "clear_dots", false));
         return nothing;
     }},
    {"canvas_move_layer",
     [](const Value& op) {
         need_number(op, "from");
         need_number(op, "to");
     },
     [](Commands& on, const Value& op, const Refs&) { return on.canvas.move_layer(need_int(op, "from"), need_int(op, "to")), nothing; }},
    {"canvas_duplicate_layer", [](const Value& op) { need_number(op, "index"); },
     [](Commands& on, const Value& op, const Refs&) { return on.canvas.duplicate_layer(need_int(op, "index")), nothing; }},
    {"canvas_merge_down", [](const Value& op) { need_number(op, "index"); },
     [](Commands& on, const Value& op, const Refs&) { return on.canvas.merge_down(need_int(op, "index")), nothing; }},
    {"canvas_export_png", [](const Value& op) { need_text(op, "path"); }, [](Commands& on, const Value& op, const Refs&) { return on.canvas.export_png(need_text(op, "path")), nothing; }},
    {"set_face_uv",
     [](const Value& op) {
         check_part_faces(op);
         if (!op["region"].array() || op["region"].array()->size() != 4) wrong("region must be [u0,v0,u1,v1] with values 0..1");
     },
     [](Commands& on, const Value& op, const Refs& refs) {
         on.model.give_uvs(need_text(op, "part"), faces(on, op, refs), need_floats(op, "region"), loose_int(op["rotation"], 0));
         return nothing;
     }},
};

void check_batch(const Value& batch) {
    if (const int version = loose_int(batch["version"], kBatchVersion); version != kBatchVersion) {
        throw BadBatch(-1, "Unsupported batch version " + std::to_string(version), "this build supports version " + std::to_string(kBatchVersion));
    }
    const Array* const ops = batch["ops"].array();
    if (!ops || ops->empty()) throw BadBatch(-1, "Batch has no ops", "\"ops\" must be a non-empty array of {\"op\":...} objects");
    std::set<std::string> refs;
    for (int i = 0; const Value& op : *ops) {
        const std::string at = "ops[" + std::to_string(i) + "]";
        if (!op.object()) throw BadBatch(i, at + " must be an object");
        const Text name = text_or_none(op, "op");
        if (!name || blank(*name)) throw BadBatch(i, at + " is missing \"op\"", "valid ops: " + op_names());
        const Op* const known = find_op(*name);
        if (!known) throw BadBatch(i, "Unknown op '" + *name + "'", "valid ops: " + op_names());
        try {
            known->check(op);
            if (const Value* const ref = op["faces"].find("ref"); ref && !refs.contains(as_text(*ref))) {
                wrong("faces ref '" + as_text(*ref) + "' is not defined by an earlier op's \"as\"");
            }
        } catch (const std::exception& e) {
            throw BadBatch(i, e.what());
        }
        if (const Text as = text_or_none(op, "as"); as && !blank(*as)) refs.insert(*as);
        ++i;
    }
}

}  // namespace

const Op* find_op(std::string_view name) {
    const auto at = std::ranges::find(kOps, name, [](const Op& op) { return std::string_view(op.name); });
    return at == std::end(kOps) ? nullptr : at;
}

std::string op_names() {
    std::string out;
    for (const Op& op : kOps) out += (out.empty() ? "" : ", ") + std::string(op.name);
    return out;
}

NoiseWish noise_of(const Value& op) {
    NoiseWish out;
    out.generator = need_text(op, "generator");
    out.seed = static_cast<std::int64_t>(maybe_float(op, "seed").value_or(0));  // as it came to be: only what a float keeps of it
    out.strength = maybe_float(op, "strength").value_or(out.strength);
    out.scale = maybe_float(op, "scale").value_or(out.scale);
    out.gradient = loose_flag(op, "gradient", false);
    out.blur = maybe_float(op, "blur").value_or(out.blur);
    out.octaves = to_int(maybe_float(op, "octaves").value_or(1));
    out.spread = maybe_float(op, "spread").value_or(out.spread);
    out.softness = maybe_float(op, "edge_softness").value_or(out.softness);
    return out;
}

Value read_batch(std::string_view json) {
    std::string error;
    auto batch = blank(json) ? std::optional(Value()) : parse_json(json, &error);
    if (!batch) throw BadBatch(-1, "Batch is not valid JSON: " + error, "expected {\"version\":1, \"ops\":[{\"op\":\"create_part\", ...}]}");
    if (!batch->object()) throw BadBatch(-1, "Batch must be a JSON object", "expected {\"version\":1, \"ops\":[...]}");
    check_batch(*batch);
    return *std::move(batch);
}

void run_batch(const Value& batch, Commands& on) {
    Refs refs;
    for (int i = 0; const Value& op : *batch["ops"].array()) {
        const std::string name = as_text(op["op"]);
        try {
            const std::optional<Ints> made = find_op(name)->run(on, op, refs);
            if (const Text as = text_or_none(op, "as"); as && !blank(*as)) refs.insert_or_assign(*as, std::pair(text_or_none(op, "part"), made.value_or(Ints())));
        } catch (const CommandError& e) {
            throw BadBatch(i, e.what(), e.hint);
        } catch (const std::exception& e) {
            throw BadBatch(i, "op '" + name + "' failed: " + e.what());
        }
        ++i;
    }
}

}  // namespace mason::editor::script
