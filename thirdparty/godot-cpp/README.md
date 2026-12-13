# godot-cpp

The engine compiles the vendored godot-cpp sources so that Dynamic Sky and Cave use one set of bindings. The binding generator uses the upstream Godot 4.7 API and the two build profiles, and SCons writes generated files under `bin/obj/embedded_world`.

The source files, generators, and API definitions come from [godot-cpp revision 507ed9d840c01a3c5b2a39af8bb4000bfac30bf5](https://github.com/godotengine/godot-cpp/tree/507ed9d840c01a3c5b2a39af8bb4000bfac30bf5). See [LICENSE.md](LICENSE.md) for the upstream license.
