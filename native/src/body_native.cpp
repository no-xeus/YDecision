#include "body_native.h"
#include <godot_cpp/core/class_db.hpp>

void BodyNative::_bind_methods() {
	godot::ClassDB::bind_method(godot::D_METHOD("get_version"), &BodyNative::get_version);
}
