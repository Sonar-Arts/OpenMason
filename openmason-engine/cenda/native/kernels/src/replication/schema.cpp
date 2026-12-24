// Errors, the handshake and the schema of Mason entity replication (mason/replication.h).

#include "common.hpp"

namespace mason::replication {

namespace {
thread_local std::string t_error;
}

int32_t fail(int32_t code, const char* text) {
    try {
        t_error = text;
    } catch (const std::bad_alloc&) {
        t_error.clear();
    }
    return code;
}

void clear_error() { t_error.clear(); }

const char* error_text() { return t_error.c_str(); }

}  // namespace mason::replication

using namespace mason::replication;

int32_t mrp_abi_version(void) { return MRP_ABI_VERSION; }

const char* mrp_last_error(void) { return error_text(); }

mrp_schema* mrp_schema_create(void) { return new (std::nothrow) mrp_schema; }

void mrp_schema_destroy(mrp_schema* schema) { delete schema; }

int32_t mrp_schema_type(mrp_schema* schema, int32_t type, const mrp_field* fields, int32_t count) {
    return guarded([&] {
        if (schema == nullptr || type < 0 || count < 0 || count > MRP_MAX_FIELDS || (fields == nullptr && count > 0)) {
            return fail(MRP_ERR_ARG, "a type needs a number >= 0 and at most 8 fields");
        }
        Type t;
        for (int32_t i = 0; i < count; i++) {
            const mrp_field& f = fields[i];
            const bool text = f.kind == MRP_TEXT;
            if (!text && f.kind != MRP_INT) return fail(MRP_ERR_ARG, "unknown kind of field");
            if ((f.flags & ~(MRP_FIELD_RESYNC | MRP_FIELD_COMMON)) != 0) return fail(MRP_ERR_ARG, "unknown field flag");
            Field field{f.kind, f.flags, {}};
            if (text && f.default_text != nullptr) field.initial.text = f.default_text;
            if (!text) field.initial.number = f.default_int;
            if (field.initial.text.size() > MRP_MAX_TEXT) return fail(MRP_ERR_ARG, "the default text is too long");
            if ((f.flags & MRP_FIELD_RESYNC) != 0) t.resync |= 1u << i;
            t.fields.push_back(std::move(field));
        }
        if (!schema->types.emplace(type, std::move(t)).second) {
            return fail(MRP_ERR_ARG, "the type is already registered");
        }
        return static_cast<int32_t>(MRP_OK);
    });
}
