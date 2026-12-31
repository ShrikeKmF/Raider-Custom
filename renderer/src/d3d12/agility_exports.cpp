// Agility SDK selection.
//
// What the documentation and the D3D12 loader do (checked against Microsoft's Agility SDK notes):
//   * d3d12.dll looks for the exports D3D12SDKVersion and D3D12SDKPath in the *main executable* of
//     the process. Arma's exe does not export them, and exports from a DLL loaded later are not
//     looked at. So the two exports below do nothing inside Arma. They are kept because they cost
//     nothing, they are what the plan asked for, and they do apply if the DLL's code is ever linked
//     into a test exe.
//   * ID3D12SDKConfiguration::SetSDKVersion can choose an SDK at run time, but only with Windows
//     Developer Mode on and before any D3D12 device exists. Members will not have Developer Mode on.
//   * ID3D12SDKConfiguration1::CreateDeviceFactory ("independent devices") lets a component create
//     a device from its own D3D12Core.dll. It needs a recent system d3d12.dll; interop.cpp tries it
//     and logs the result. Whether it works without Developer Mode on members' Windows versions is
//     to be confirmed on a member's PC (package 3 test).
//   * Otherwise the Windows D3D12 runtime is used. Everything the renderer relies on is then
//     checked at start (feature level 12_0, shader model 6.6, resource binding tier 3). Shader
//     model 6.6 from the in-box runtime needs Windows 11, or Windows 10 with a runtime that
//     reports it; if the check fails the renderer stays off and says why.
//
// D3D12Core.dll ships in the folder "D3D12" next to rtg_renderer_x64.dll.
#include <windows.h>
#include <d3d12.h>

extern "C" {
__declspec(dllexport) extern const UINT D3D12SDKVersion = D3D12_SDK_VERSION;
__declspec(dllexport) extern const char* D3D12SDKPath = ".\\D3D12\\";
}
