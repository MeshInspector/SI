#pragma once
#ifdef _WIN32
#ifdef SMILEINSPECTORPLUGINS_EXPORTS
#define SMILEINSPECTORPLUGINS_API __declspec( dllexport )
#else
#define SMILEINSPECTORPLUGINS_API __declspec( dllimport )
#endif
#define SMILEINSPECTORPLUGINS_CLASS
#else
#ifndef EMSCRIPTEN
// to fix undefined reference to `typeinfo/vtable
#define SMILEINSPECTORPLUGINS_API __attribute__( ( visibility( "default" ) ) )
#define SMILEINSPECTORPLUGINS_CLASS __attribute__( ( visibility( "default" ) ) )
#else
// wasm links statically, nothing to export
#define SMILEINSPECTORPLUGINS_API
#define SMILEINSPECTORPLUGINS_CLASS
#endif // EMSCRIPTEN
#endif
