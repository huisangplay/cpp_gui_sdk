// ============================================================================
//  crypto_tool — a small GUI front-end over the SDK's crypto module.
//
//  What it does:
//
//    * You type a key into the "Key" field, or press "Generate" to have
//      one made for you.
//    * You pick a SYMMETRIC cipher: AES-256-CBC or AES-256-GCM.
//    * You type the plaintext into the input pane.
//    * Press "Encrypt" and the ciphertext comes out, hex-encoded, with the
//      salt and the nonce packed in so it can be decrypted again.
//    * Paste a ciphertext back into the input pane, press "Decrypt", and
//      the plaintext comes out.
//
//  THE KEY IS SHOWN IN PLAIN TEXT
//  ------------------------------
//  The key field is NOT a password field. A key that cannot be read
//  cannot be copied, and a key that cannot be copied cannot be pasted
//  back in to decrypt — which would make the tool useless for its own
//  purpose. The key is a secret you manage, not a password you hide.
//
//  The "Generate" button fills the field with a fresh random key, so you
//  do not have to invent one.
//
//  THE WORKER THREAD
//  -----------------
//  Encryption of a large input is not instantaneous, and doing it on the UI
//  thread would freeze the window. So the work runs on a worker, and the
//  worker reports back through MODELS — the same pattern as sample 12.
//
//  A worker may only touch MODELS. It may not touch a widget, because the
//  widget's HWND belongs to the UI thread. That is why every result here
//  arrives as an `Observable<std::wstring>` write rather than as a
//  `SetText()` call.
//
//  WHAT IS SAFE FROM A WORKER THREAD
//  ---------------------------------
//    * `Observable::set(...)` — the value lands immediately, and the push
//      into the widget is marshalled onto the UI thread by the SDK.
//    * `Application::postToUi(fn)` — an arbitrary callback, run on the UI
//      thread.
//
//  WHAT IS NOT
//  ----------
//    * every widget setter — they touch the widget's HWND.
// ============================================================================

#include "../gui.hpp"
#include "crypto_format.hpp"

#include <atomic>
#include <string>
#include <thread>

using namespace gui;
using namespace utils::crypto;

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    Application app{ ApplicationOptions{ .density = Density::Comfortable } };

    // ══════════════════════════════════════════════════════════════════════
    //  The MODELS — the channel between the worker and the UI
    // ══════════════════════════════════════════════════════════════════════
    //
    // They are declared BEFORE the widgets, because the widgets bind to
    // them.
    Observable<std::wstring> input{ L"" };
    Observable<std::wstring> keyText{ L"" };
    Observable<SymCipher>     cipher{ SymCipher::AesGcm };
    Observable<std::wstring> output{ L"" };
    Observable<std::wstring> statusText{ L"ready" };

    std::atomic<bool> busy{ false };
    std::atomic<bool> cancel{ false };

    // ══════════════════════════════════════════════════════════════════════
    //  The widgets
    // ══════════════════════════════════════════════════════════════════════
    auto root = std::make_unique<VStack>();
    root->spacing = 10;
    root->paddingLeft = root->paddingRight = 14;
    root->paddingTop = root->paddingBottom = 14;

    root->Add(Label{ Label::Options{
        .text = L"AES-256 encryption. The key is stretched with PBKDF2-HMAC-SHA256.",
    } });

    // ── The key ──────────────────────────────────────────────────────────
    //
    // Shown IN PLAIN TEXT, on purpose — see the note at the top of this
    // file. The field is bound to the model, so "Generate" can fill it and
    // the model follows.
    auto keyRow = std::make_unique<HStack>();
    keyRow->spacing = 8;

    keyRow->Add(Label{ Label::Options{ .text = L"Key:" } });

    auto keyEdit = std::make_unique<Edit>(Edit::Options{
        .text        = L"",
        .placeholder = L"type a key, or press Generate",
    });
    keyEdit->fixedWidth = 300;
    keyEdit->bind(&keyText);
    keyRow->Add(std::move(keyEdit));

    auto genBtn = std::make_unique<Button>(Button::Options{ .text = L"Generate" });
    Button* genPtr = genBtn.get();

    auto copyKeyBtn = std::make_unique<Button>(Button::Options{ .text = L"Copy key" });
    Button* copyKeyPtr = copyKeyBtn.get();

    keyRow->Add(std::move(genBtn));
    keyRow->Add(std::move(copyKeyBtn));
    root->Add(std::move(keyRow));

    // ── The cipher choice ───────────────────────────────────────────────
    //
    // The combo box is bound to a model that holds the CHOICE, so the
    // encrypt button reads the mode from the model rather than from the
    // control.
    auto modeRow = std::make_unique<HStack>();
    modeRow->spacing = 8;

    modeRow->Add(Label{ Label::Options{ .text = L"Cipher:" } });

    auto combo = std::make_unique<ComboBox>(ComboBox::Options{
        .items = {
            CipherName(SymCipher::AesGcm),
            CipherName(SymCipher::AesCbc),
        },
        .selectedIndex = 0,
    });
    combo->fixedWidth = 300;

    // The combo's own `onSelect` writes the CHOICE into the model. The
    // combo's built-in binding is a TEXT binding, but this model holds an
    // enum rather than a string — so the two are kept apart and the
    // selection handler does the mapping.
    ComboBox* comboPtr = combo.get();
    comboPtr->onSelect.connect([&cipher](const SelectEvent& e) {
        if (e.index == 0)      cipher.set(SymCipher::AesGcm);
        else if (e.index == 1) cipher.set(SymCipher::AesCbc);
    });
    modeRow->Add(std::move(combo));

    root->Add(std::move(modeRow));

    // ── The input ───────────────────────────────────────────────────────
    //
    // A MULTILINE edit, so a paragraph can be pasted in. It carries the
    // plaintext on the way out and the ciphertext on the way in.
    auto inputEdit = std::make_unique<Edit>(Edit::Options{
        .text        = L"",
        .placeholder = L"plaintext to encrypt, or a ciphertext to decrypt",
        .multiline   = true,
    });
    inputEdit->setFlexGrowY(1.0);
    inputEdit->bind(&input);
    root->Add(std::move(inputEdit));

    // ── The buttons ─────────────────────────────────────────────────────
    auto buttonRow = std::make_unique<HStack>();
    buttonRow->spacing = 8;

    auto encryptBtn = std::make_unique<Button>(Button::Options{ .text = L"Encrypt" });
    Button* encryptPtr = encryptBtn.get();

    auto decryptBtn = std::make_unique<Button>(Button::Options{ .text = L"Decrypt" });
    Button* decryptPtr = decryptBtn.get();

    auto cancelBtn = std::make_unique<Button>(Button::Options{ .text = L"Cancel" });
    cancelBtn->enabled = false;
    Button* cancelPtr = cancelBtn.get();

    auto copyBtn = std::make_unique<Button>(Button::Options{ .text = L"Copy result" });
    Button* copyPtr = copyBtn.get();

    buttonRow->Add(std::move(encryptBtn));
    buttonRow->Add(std::move(decryptBtn));
    buttonRow->Add(std::move(cancelBtn));
    buttonRow->Add(std::move(copyBtn));
    root->Add(std::move(buttonRow));

    // ── The result ──────────────────────────────────────────────────────
    auto outputEdit = std::make_unique<Edit>(Edit::Options{
        .text      = L"",
        .multiline = true,
    });
    outputEdit->setFlexGrowY(1.0);
    outputEdit->SetReadOnly(true);
    outputEdit->bind(&output);
    root->Add(std::move(outputEdit));

    // ── The status line ─────────────────────────────────────────────────
    auto status = std::make_unique<Label>(Label::Options{ .text = L"ready" });
    status->bind(&statusText);
    root->Add(std::move(status));

    // ── Generate a key ──────────────────────────────────────────────────
    //
    // The key is generated on the UI thread — it is a handful of bytes
    // from the CSPRNG, and doing it here means the field updates in the
    // same event that pressed the button.
    genPtr->onClick.connect([&](const ClickEvent&) {
        const std::wstring generated = GenerateKey();
        keyText.set(generated);
        statusText.set(L"generated a " +
                       std::to_wstring(generated.size()) +
                       L"-character key");
    });

    copyKeyPtr->onClick.connect([&](const ClickEvent&) {
        const std::wstring text = keyText.get();
        if (text.empty()) {
            statusText.set(L"there is no key to copy");
            return;
        }
        if (Clipboard::SetText(text)) statusText.set(L"the key was copied");
        else                          statusText.set(L"the clipboard is busy");
    });

    // ── The work ────────────────────────────────────────────────────────
    //
    // ONE worker, started per click. It runs the cipher and reports
    // through the models. The buttons are widgets, so enabling and
    // disabling them goes through `postToUi`.
    //
    // The key and the input are read from the models INSIDE the worker —
    // reading a model is thread-safe, and reading it inside the worker
    // means the worker uses exactly the values that were on screen when it
    // started.
    auto runJob = [&](bool encrypting) {
        if (busy.load()) return;

        const std::wstring key = keyText.get();
        if (key.empty()) {
            statusText.set(L"a key is required — type one or press Generate");
            return;
        }

        busy.store(true);
        cancel.store(false);
        statusText.set(encrypting ? L"encrypting ..." : L"decrypting ...");
        output.set(L"");

        std::thread worker([&, encrypting, key] {
            const std::string text = ToUtf8(input.get());
            const SymCipher mode = cipher.get();

            if (encrypting) {
                const auto hex = EncryptToHex(mode, text, key);
                if (!hex) {
                    statusText.set(L"encryption failed");
                    return;
                }
                if (cancel.load()) { statusText.set(L"cancelled"); return; }
                output.set(FromUtf8(*hex));
                statusText.set(L"encrypted " +
                               std::to_wstring(hex->size() / 2) + L" bytes");
            } else {
                const auto plain = DecryptFromHex(text, key, mode);
                if (!plain) {
                    statusText.set(L"decrypt failed — wrong key, or the input "
                                   L"is not a ciphertext");
                    return;
                }
                if (cancel.load()) { statusText.set(L"cancelled"); return; }
                output.set(FromUtf8(*plain));
                statusText.set(L"decrypted");
            }

            // The BUTTONS are widgets, so that part goes through
            // `postToUi`.
            app.postToUi([encryptPtr, decryptPtr, cancelPtr] {
                encryptPtr->enabled = true;
                decryptPtr->enabled = true;
                cancelPtr->enabled   = false;
            });
            busy.store(false);
        });
        worker.detach();
    };

    encryptPtr->onClick.connect([&](const ClickEvent&) {
        // Disable the buttons for the duration of the job. This is a
        // widget operation, so it happens on the UI thread — which is
        // where the click handler already runs.
        encryptPtr->enabled = false;
        decryptPtr->enabled = false;
        cancelPtr->enabled   = true;
        runJob(true);
    });

    decryptPtr->onClick.connect([&](const ClickEvent&) {
        encryptPtr->enabled = false;
        decryptPtr->enabled = false;
        cancelPtr->enabled   = true;
        runJob(false);
    });

    cancelPtr->onClick.connect([&](const ClickEvent&) {
        cancel.store(true);
        statusText.set(L"cancelling ...");
    });

    copyPtr->onClick.connect([&](const ClickEvent&) {
        const std::wstring text = output.get();
        if (text.empty()) {
            statusText.set(L"there is no result to copy");
            return;
        }
        if (Clipboard::SetText(text)) statusText.set(L"the result was copied");
        else                          statusText.set(L"the clipboard is busy");
    });

    // ── Show it ─────────────────────────────────────────────────────────
    Window win;
    win.title   = L"crypto tool — AES-256";
    win.size    = { 780, 600 };
    win.content = std::move(root);
    win.show(app);

    return app.Run();
}
