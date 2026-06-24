#pragma pop_macro("TEXT")
#pragma pop_macro("STDCALL")
#undef InterlockedExchange

// Re-enable any warnings we disabled
#ifdef _MSC_VER
#pragma warning(pop)
#endif
