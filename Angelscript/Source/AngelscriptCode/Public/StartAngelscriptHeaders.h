// Need to disable some casting warnings. Trust us MSVC we know what we're doing
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4191)
#endif

#pragma push_macro("TEXT")
#pragma push_macro("STDCALL")
#undef TEXT
