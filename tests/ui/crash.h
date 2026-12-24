#pragma once
// Writes where the program crashed (all threads' culprit first, with names) to <file>.
void catchCrashes(const wchar_t* file);
extern bool g_quitWanted;
void waitForCrash();  // before the end: let a report in progress finish
