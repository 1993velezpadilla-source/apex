#pragma once
// Include at the end of Main.cpp only. Keep the Windows SDK out of other
// project/document translation units and out of cross-platform probes.
#if JUCE_WINDOWS && __has_include(<winrt/Windows.ApplicationModel.DataTransfer.h>)
 #include <unknwn.h>
 // The SDK 26100 projections include <experimental/coroutine> under
 // /std:c++17, even for callback-only code. Limit this compatibility
 // switch to those SDK headers. The share path does not use /await.
 #pragma push_macro("_SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS")
 #ifndef _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS
  #define _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS
 #endif
 #include <winrt/Windows.Foundation.h>
 #include <winrt/Windows.Foundation.Collections.h>
 #include <winrt/Windows.Storage.h>
 #include <winrt/Windows.ApplicationModel.DataTransfer.h>
 #pragma pop_macro("_SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS")
 #pragma comment(lib, "windowsapp.lib")

namespace DAW::ProjectShare
{
namespace Transfer = winrt::Windows::ApplicationModel::DataTransfer;
namespace Storage = winrt::Windows::Storage;

// HWND interop is a two-method COM interface outside the WinRT metadata.
// Declare its documented ABI locally to keep unrelated shell declarations
// (including the shell service IDs) out of JUCE's application entry point.
struct __declspec(uuid("3A3DCD6C-3EAB-43DC-BCDE-45671CE800C8")) WindowShareInterop : ::IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetForWindow(HWND, REFIID, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ShowShareUIForWindow(HWND) = 0;
};

// JUCE initializes the GUI thread as an OLE STA. Pair each successful
// WinRT initialization here with a release on that same thread.
static Transfer::DataTransferManager manager{nullptr};
static winrt::event_token token{};
static bool initialized = false;

void shutdown()
{
    if (manager && token.value != 0) manager.DataRequested(token);
    token = {};
    manager = nullptr;
    if (initialized) winrt::uninit_apartment();
    initialized = false;
}

bool showNative(juce::Component& parent, const juce::File& package)
{
    auto* peer = parent.getPeer();
    if (!peer) return false;
    const auto hwnd = static_cast<HWND>(peer->getNativeHandle());
    if (!hwnd) return false;
    shutdown();

    try
    {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        initialized = true;
        const auto interop = winrt::get_activation_factory<Transfer::DataTransferManager, WindowShareInterop>();
        winrt::check_hresult(interop->GetForWindow(hwnd, winrt::guid_of<Transfer::IDataTransferManager>(),
                                                  winrt::put_abi(manager)));
        token = manager.DataRequested([package](const auto&, const Transfer::DataRequestedEventArgs& args)
        {
            // DataRequested runs on the GUI apartment. Defer completion
            // while the system resolves the snapshot instead of blocking it.
            const auto request = args.Request();
            const auto deferred = request.GetDeferral();
            try
            {
                request.Data().Properties().Title(package.getFileNameWithoutExtension().toWideCharPointer());
                Storage::StorageFile::GetFileFromPathAsync(package.getFullPathName().toWideCharPointer())
                    .Completed([request, deferred](const auto& result, auto)
                    {
                        try
                        {
                            auto items = winrt::single_threaded_vector<Storage::IStorageItem>();
                            items.Append(result.GetResults());
                            request.Data().SetStorageItems(items, true);
                        }
                        catch (const winrt::hresult_error&)
                        {
                            request.FailWithDisplayText(L"Unable to share this APEX project. Use Save a Copy.");
                        }
                        deferred.Complete();
                    });
            }
            catch (const winrt::hresult_error&)
            {
                request.FailWithDisplayText(L"Unable to share this APEX project. Use Save a Copy.");
                deferred.Complete();
            }
        });
        winrt::check_hresult(interop->ShowShareUIForWindow(hwnd));
        return true;
    }
    catch (const winrt::hresult_error&)
    {
        shutdown();
        return false;
    }
}
}
#elif JUCE_WINDOWS
namespace DAW::ProjectShare
{
bool showNative(juce::Component&, const juce::File&) { return false; }
void shutdown() {}
}
#endif
