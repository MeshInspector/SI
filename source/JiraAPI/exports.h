#pragma once
#ifdef _WIN32
#ifdef JIRAAPI_EXPORT
#define JIRAAPI_API __declspec( dllexport )
#else
#define JIRAAPI_API __declspec( dllimport )
#endif
#define JIRAAPI_CLASS
#else
#ifndef EMSCRIPTEN
// to fix undefined reference to `typeinfo/vtable
#define JIRAAPI_API __attribute__( ( visibility( "default" ) ) )
#define JIRAAPI_CLASS __attribute__( ( visibility( "default" ) ) )
#else
// wasm links statically, nothing to export
#define JIRAAPI_API
#define JIRAAPI_CLASS
#endif // EMSCRIPTEN
#endif
