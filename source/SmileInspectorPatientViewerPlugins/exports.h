#pragma once
#ifdef _WIN32
#ifdef SMILEINSPECTOR_PATIENTVIEWERPLUGINS_EXPORTS
#define PATIENTVIEWERPLUGINS_API __declspec( dllexport )
#else
#define PATIENTVIEWERPLUGINS_API __declspec( dllimport )
#endif
#define PATIENTVIEWERPLUGINS_CLASS
#else
#ifndef EMSCRIPTEN
// to fix undefined reference to `typeinfo/vtable
#define PATIENTVIEWERPLUGINS_API __attribute__( ( visibility( "default" ) ) )
#define PATIENTVIEWERPLUGINS_CLASS __attribute__( ( visibility( "default" ) ) )
#else
// wasm links statically, nothing to export
#define PATIENTVIEWERPLUGINS_API
#define PATIENTVIEWERPLUGINS_CLASS
#endif // EMSCRIPTEN
#endif
