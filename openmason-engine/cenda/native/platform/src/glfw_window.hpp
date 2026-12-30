// For a program that links this layer into itself (the editor): GLFW's own handle, which its interface library wants.
#pragma once

struct GLFWwindow;
struct mpl_window;

namespace mason::platform {

GLFWwindow* glfw_window(const mpl_window* w);

}  // namespace mason::platform
