/* PES6PORT — the PSP on-screen keyboard as an Android dialog (runtime/common/osk.c).
 *
 * The game asks for a WIRELESS player-file name; this shows a dialog with a
 * text field and the phone's own keyboard, and hands the answer back through
 * done(), a native method the host registers (runtime/android/main.c). Only
 * printable ASCII is accepted: the game's font has nothing else.
 */
package com.pes6port;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Dialog;
import android.content.DialogInterface;
import android.graphics.drawable.ColorDrawable;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.Window;
import android.text.InputFilter;
import android.text.InputType;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;

public final class TextPrompt {
    private static native void done(boolean ok, String text);

    private static boolean answered;

    public static void show(final Activity activity, final String title, final String initial, final int max) {
        activity.runOnUiThread(() -> {
            answered = false;
            final EditText field = new EditText(activity);
            field.setSingleLine(true);
            field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
            field.setImeOptions(EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
            field.setFilters(filters(max));
            field.setTextColor(0xFF000000);                /* some phones draw a white field: dark letters */
            field.setBackgroundColor(0xFFFFFFFF);
            field.setText(initial);
            field.setSelectAllOnFocus(true);

            final AlertDialog dialog = new AlertDialog.Builder(activity, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                    .setTitle(title.isEmpty() ? ("es".equals(java.util.Locale.getDefault().getLanguage()) ? "Nombre" : "Name") : title)
                    .setView(field)
                    .setPositiveButton(android.R.string.ok, (d, w) -> answer(true, field.getText().toString().trim(), initial))
                    .setNegativeButton(android.R.string.cancel, (d, w) -> answer(false, initial, initial))
                    .setOnCancelListener(d -> answer(false, initial, initial))
                    .create();
            field.setOnEditorActionListener((v, id, ev) -> {
                if (id != EditorInfo.IME_ACTION_DONE) return false;
                dialog.getButton(DialogInterface.BUTTON_POSITIVE).performClick();
                return true;
            });
            dialog.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE);
            dialog.show();
            field.requestFocus();
        });
    }

    /* Only the keyboard: the field is invisible and the menu draws what is typed (typed()), so the
     * screen stays as it was. Done, Back or a touch outside keep the text. */
    private static volatile String current;

    public static String typed() { return current; }

    public static void showInline(final Activity activity, final String title, final String initial, final int max) {
        current = initial;
        activity.runOnUiThread(() -> {
            answered = false;
            final EditText field = new EditText(activity);
            field.setSingleLine(true);
            field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
            field.setImeOptions(EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI
                                | EditorInfo.IME_FLAG_NO_FULLSCREEN);
            field.setFilters(filters(max));
            field.setText(initial);
            field.setSelection(field.getText().length());
            field.setAlpha(0f);
            field.addTextChangedListener(new TextWatcher() {
                @Override public void beforeTextChanged(CharSequence s, int start, int count, int after) { }
                @Override public void onTextChanged(CharSequence s, int start, int before, int count) { current = s.toString(); }
                @Override public void afterTextChanged(Editable s) { }
            });
            final Dialog dialog = new Dialog(activity);
            dialog.requestWindowFeature(Window.FEATURE_NO_TITLE);
            dialog.setContentView(field);
            dialog.setCanceledOnTouchOutside(true);
            dialog.setOnDismissListener(d -> answer(true, field.getText().toString().trim(), initial));
            field.setOnEditorActionListener((v, id, ev) -> {
                if (id != EditorInfo.IME_ACTION_DONE) return false;
                dialog.dismiss();
                return true;
            });
            final Window w = dialog.getWindow();
            w.setBackgroundDrawable(new ColorDrawable(0));
            w.clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
            w.setGravity(Gravity.TOP | Gravity.LEFT);
            w.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE
                               | WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING);
            dialog.show();
            w.setLayout(1, 1);
            field.requestFocus();
        });
    }

    /* Printable ASCII only (the game's font), up to `max`. */
    private static InputFilter[] filters(int max) {
        final InputFilter ascii = (src, start, end, dst, dstart, dend) -> {
            StringBuilder kept = new StringBuilder();
            for (int i = start; i < end; i++) {
                char c = src.charAt(i);
                if (c >= 0x20 && c < 0x7F) kept.append(c);
            }
            return kept.length() == end - start ? null : kept.toString();
        };
        return max > 0 ? new InputFilter[] { ascii, new InputFilter.LengthFilter(max) } : new InputFilter[] { ascii };
    }

    private static void answer(boolean ok, String text, String initial) {
        if (answered) return;
        answered = true;
        if (ok && text.isEmpty()) { ok = false; text = initial; }   /* an empty name is no name */
        done(ok, text);
    }
}
