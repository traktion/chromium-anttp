// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "components/anttp/browser/anttp_write_prompt.h"
#include "components/constrained_window/constrained_window_views.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/models/dialog_model_field.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/views/widget/widget.h"

namespace anttp {

namespace {

// The strings aren't in a .grd file, as that would mean changing core files.

// Runs the callback once, whichever way the dialog goes away.
class PromptDelegate : public ui::DialogModelDelegate {
 public:
  explicit PromptDelegate(base::OnceCallback<void(WriteChoice)> callback)
      : callback_(std::move(callback)) {}
  ~PromptDelegate() override { Choose(WriteChoice::kClosed); }

  void set_widget(base::WeakPtr<views::Widget> widget) {
    widget_ = std::move(widget);
  }

  // Runs whenever the dialog closes without a choice. It is only the user's
  // doing if they used Esc or a close button.
  void OnClosing() {
    if (!widget_) {
      return;
    }
    const auto reason = widget_->closed_reason();
    if (reason == views::Widget::ClosedReason::kEscKeyPressed ||
        reason == views::Widget::ClosedReason::kCloseButtonClicked) {
      Choose(WriteChoice::kDismissed);
    }
  }

  void Choose(WriteChoice choice) {
    if (callback_) {
      std::move(callback_).Run(choice);
    }
  }

  void ChooseAndClose(WriteChoice choice) {
    Choose(choice);
    dialog_model()->host()->Close();  // Deletes `this`.
  }

 private:
  base::OnceCallback<void(WriteChoice)> callback_;
  base::WeakPtr<views::Widget> widget_;
};

// The whole address. Labels cut off words that don't fit on a line, so this
// adds zero-width spaces to let it wrap.
std::u16string AddressText(const url::Origin& app) {
  constexpr size_t kChunk = 8;
  const std::u16string address = base::UTF8ToUTF16(app.Serialize());
  std::u16string text;
  for (size_t i = 0; i < address.size(); i += kChunk) {
    if (i > 0) {
      text += u'\u200B';
    }
    text += address.substr(i, kChunk);
  }
  return text;
}

}  // namespace

bool CanShowWritePrompt() {
  return true;
}

void ShowWritePrompt(content::WebContents* web_contents,
                     const url::Origin& app,
                     bool is_shared,
                     base::OnceCallback<void(WriteChoice)> callback) {
  auto owned_delegate = std::make_unique<PromptDelegate>(std::move(callback));
  PromptDelegate* delegate = owned_delegate.get();
  constexpr char16_t kLimited[] = u"Allow for 15 minutes";

  ui::DialogModel::Builder builder(std::move(owned_delegate));
  builder.SetInternalName(kWritePromptName)
      .SetTitle(u"Allow this app to write to the network?")
      .AddParagraph(ui::DialogModelLabel(AddressText(app)))
      .AddParagraph(ui::DialogModelLabel(
          u"If you allow it, it can spend from your wallet and use your app "
          u"key without asking again. Then try again in the app."));
  // The callbacks can't outlive the delegate: the model owns both.
  if (is_shared) {
    builder
        .AddParagraph(ui::DialogModelLabel(
            u"Every app opened from this address shares this permission, so "
            u"it can only be given for a limited time."))
        .AddOkButton(base::BindOnce(&PromptDelegate::Choose,
                                    base::Unretained(delegate),
                                    WriteChoice::kAllowForLimitedTime),
                     ui::DialogModel::Button::Params().SetLabel(kLimited));
  } else {
    builder
        .AddOkButton(
            base::BindOnce(&PromptDelegate::Choose, base::Unretained(delegate),
                           WriteChoice::kAllowAlways),
            ui::DialogModel::Button::Params().SetLabel(u"Always allow"))
        .AddExtraButton(base::BindRepeating(
                            [](PromptDelegate* delegate, const ui::Event&) {
                              delegate->ChooseAndClose(
                                  WriteChoice::kAllowForLimitedTime);
                            },
                            base::Unretained(delegate)),
                        ui::DialogModel::Button::Params().SetLabel(kLimited));
  }
  builder
      .AddCancelButton(
          base::BindOnce(&PromptDelegate::Choose, base::Unretained(delegate),
                         WriteChoice::kBlock),
          ui::DialogModel::Button::Params().SetLabel(u"Block"))
      .SetCloseActionCallback(base::BindOnce(&PromptDelegate::OnClosing,
                                             base::Unretained(delegate)))
      // It can appear while the user is typing, so Enter must not choose.
      .OverrideDefaultButton(ui::mojom::DialogButton::kNone)
      .SetIsAlertDialog();
  delegate->set_widget(
      constrained_window::ShowWebModal(builder.Build(), web_contents)
          ->GetWeakPtr());
}

void ShowWriteError(content::WebContents* web_contents,
                    const url::Origin& app,
                    const std::u16string& reason) {
  ui::DialogModel::Builder builder;
  builder.SetInternalName(kWriteErrorName)
      .SetTitle(u"Your choice wasn't saved")
      .AddParagraph(ui::DialogModelLabel(AddressText(app)))
      .AddParagraph(ui::DialogModelLabel(reason))
      .AddOkButton(base::DoNothing());
  constrained_window::ShowWebModal(builder.Build(), web_contents);
}

}  // namespace anttp
