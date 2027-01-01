// Стандартный DllEntryPoint для DirectShow-фильтров на BaseClasses — сам
// DllMain/DllGetClassObject/DllCanUnloadNow реализованы в strmbase (dllentry.cpp),
// здесь остаётся только зарегистрировать точку входа модуля.
#include <streams.h>
#include <initguid.h>

extern "C" BOOL WINAPI DllMain(HINSTANCE hInstance, ULONG ulReason, LPVOID lpReserved) {
    return DllEntryPoint(hInstance, ulReason, lpReserved);
}
