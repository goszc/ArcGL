#pragma once

#if defined(_WIN32)
#define ARCGL_API __declspec(dllexport)
#else
#define ARCGL_API
#endif
