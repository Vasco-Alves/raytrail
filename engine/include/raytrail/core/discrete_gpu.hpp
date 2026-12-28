#pragma once

// On a laptop with two GPUs, asks for the discrete one: without this, Windows
// gives a program its driver doesn't know the integrated GPU, which path traces
// many times slower. The NVIDIA and AMD drivers look for these two names among
// what the .exe exports, so a program includes this once, in the file with its
// main(): exported from a library they do nothing, and from two files they
// don't link.

#ifdef _WIN32
extern "C" {
	__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
	__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif
