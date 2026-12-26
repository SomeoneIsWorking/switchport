package io.github.someoneisworking.cardtrial;

import android.app.Activity;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.style.ForegroundColorSpan;
import android.util.Log;
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.IOException;

/** Shows what the phone's graphics driver has and whether the card finishes the trial's work. */
public final class CardTrial extends Activity {
    private static final String TAG = "cardtrial";
    private static final int GOOD = Color.rgb(90, 200, 110);
    private static final int BAD = Color.rgb(240, 100, 90);
    private static final int MARGIN = 32;

    private TextView results;
    private TextView details;
    private Button start;
    private Report report;

    static {
        System.loadLibrary("cardtrial");
    }

    private static native void run(CardTrial report);

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        report = new Report(getFilesDir());
        results = new TextView(this);
        results.setTextSize(18);
        details = new TextView(this);
        details.setTextSize(13);
        details.setTextIsSelectable(true);
        start = new Button(this);
        start.setText("Try again");
        start.setOnClickListener(view -> begin());
        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.addView(results);
        column.addView(start);
        column.addView(details);
        ScrollView all = new ScrollView(this);
        all.addView(column);
        all.setOnApplyWindowInsetsListener((view, insets) -> {
            android.graphics.Insets bars =
                insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            column.setPadding(bars.left + MARGIN, bars.top + MARGIN, bars.right + MARGIN, bars.bottom + MARGIN);
            return insets;
        });
        setContentView(all);
        String before = read();
        if (before.isEmpty()) {
            begin();
        } else {
            show(results, "RESULT: FAIL, the last trial ended at its last line below");
            details.setText(before);
        }
    }

    private String read() {
        try {
            return report.unfinished();
        } catch (IOException error) {
            Log.e(TAG, "the last report cannot be read", error);
            return "";
        }
    }

    private void begin() {
        try {
            report.clear();
        } catch (IOException error) {
            Log.e(TAG, "the report cannot be written", error);
        }
        results.setText("");
        details.setText("");
        start.setEnabled(false);
        new Thread(() -> {
            line("Phone: " + Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE);
            run(this);
            runOnUiThread(() -> start.setEnabled(true));
        }, "trial").start();
    }

    /** Called for each line, from the trial's thread. */
    void line(String text) {
        Log.i(TAG, text);
        try {
            report.add(text);
        } catch (IOException error) {
            Log.e(TAG, "the report cannot be written", error);
        }
        runOnUiThread(() -> show(text.startsWith("RESULT") ? results : details, text));
    }

    private static void show(TextView view, String text) {
        SpannableStringBuilder line = new SpannableStringBuilder(text + "\n");
        boolean bad = text.contains("FAIL") || text.contains("MISSING") || text.contains("not possible");
        if (bad || text.endsWith("pass")) {
            line.setSpan(new ForegroundColorSpan(bad ? BAD : GOOD), 0, text.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }
        view.append(line);
    }
}
