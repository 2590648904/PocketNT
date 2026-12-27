package com.pocketnt.app;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.Insets;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.Editable;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.widget.BaseAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.GridView;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * The programs of Windows as Android shows apps, with an icon of its own in the launcher. A tap opens one in an Android
 * window, and starts Windows for it if need be, without the desktop; a long press puts it on the home screen.
 */
public final class AppsActivity extends Activity {
    private final Handler main = new Handler(Looper.getMainLooper());
    private final List<WindowsApps.App> all = new ArrayList<>(), found = new ArrayList<>();
    private EditText search;
    private LinearLayout nothing;
    private long read = -1;  // which list is shown: when its file was written
    private boolean reading;

    private final BaseAdapter grid = new BaseAdapter() {
        @Override
        public int getCount() {
            return found.size();
        }

        @Override
        public Object getItem(int at) {
            return found.get(at);
        }

        @Override
        public long getItemId(int at) {
            return at;
        }

        @Override
        public View getView(int at, View old, ViewGroup parent) {
            LinearLayout cell = (LinearLayout) old;
            if (cell == null) {
                cell = new LinearLayout(AppsActivity.this);
                cell.setOrientation(LinearLayout.VERTICAL);
                cell.setGravity(Gravity.CENTER_HORIZONTAL);
                cell.setPadding(dp(4), dp(10), dp(4), dp(10));
                cell.addView(new ImageView(AppsActivity.this), new LinearLayout.LayoutParams(dp(48), dp(48)));
                TextView t = new TextView(AppsActivity.this);
                t.setTextSize(12);
                t.setTextColor(Color.WHITE);
                t.setGravity(Gravity.CENTER_HORIZONTAL);
                t.setLines(2);
                t.setEllipsize(TextUtils.TruncateAt.END);
                t.setPadding(0, dp(6), 0, 0);
                cell.addView(t, new LinearLayout.LayoutParams(-1, -2));
            }
            WindowsApps.App a = found.get(at);
            ImageView icon = (ImageView) cell.getChildAt(0);
            if (a.icon != null) icon.setImageBitmap(a.icon);
            else icon.setImageResource(R.drawable.ic_launcher);
            ((TextView) cell.getChildAt(1)).setText(a.name);
            return cell;
        }
    };

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (!Session.get(this).kernel.installed()) {  // the setup is there
            toDesktop();
            finish();
            return;
        }
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setBackgroundColor(getColor(R.color.start));
        page.setOnApplyWindowInsetsListener((v, in) -> {
            Insets i = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
            v.setPadding(i.left + dp(8), i.top + dp(8), i.right + dp(8), i.bottom);
            return WindowInsets.CONSUMED;
        });

        search = new EditText(this);
        search.setHint(R.string.apps_search);
        search.setTextColor(Color.WHITE);
        search.setHintTextColor(0xB0FFFFFF);
        search.setSingleLine();
        search.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence s, int start, int count, int after) { }

            @Override
            public void onTextChanged(CharSequence s, int start, int before, int count) { }

            @Override
            public void afterTextChanged(Editable s) {
                filter();
            }
        });
        page.addView(search, new LinearLayout.LayoutParams(-1, -2));

        GridView view = new GridView(this);
        view.setNumColumns(GridView.AUTO_FIT);
        view.setColumnWidth(dp(84));
        view.setStretchMode(GridView.STRETCH_COLUMN_WIDTH);
        view.setAdapter(grid);
        view.setOnItemClickListener((p, v, at, id) -> startActivity(ProgramActivity.starter(this, found.get(at))));
        view.setOnItemLongClickListener((p, v, at, id) -> {
            WindowsApps.App a = found.get(at);
            ProgramActivity.pin(this, a.path, a.name, a.icon, ProgramActivity.starter(this, a));
            return true;
        });
        page.addView(view, new LinearLayout.LayoutParams(-1, 0, 1));

        nothing = new LinearLayout(this);
        nothing.setOrientation(LinearLayout.VERTICAL);
        nothing.setGravity(Gravity.CENTER);
        nothing.setPadding(dp(24), dp(24), dp(24), dp(24));
        TextView why = new TextView(this);
        why.setText(R.string.apps_none);
        why.setTextColor(Color.WHITE);
        why.setTextSize(16);
        why.setGravity(Gravity.CENTER);
        nothing.addView(why);
        Button open = new Button(this);
        open.setText(R.string.ready_open);
        open.setOnClickListener(v -> toDesktop());
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-2, -2);
        lp.topMargin = dp(16);
        nothing.addView(open, lp);
        nothing.setVisibility(View.GONE);
        page.addView(nothing, new LinearLayout.LayoutParams(-1, -1));
        setContentView(page);
        view.requestFocus();  // not the search: the keyboard would come
    }

    @Override
    protected void onStart() {
        super.onStart();
        if (search == null) return;
        Session.get(this).listPrograms();  // something may have been installed
        look.run();
    }

    @Override
    protected void onStop() {
        super.onStop();
        main.removeCallbacks(look);
    }

    /** Windows writes the list when it gets to it. */
    private final Runnable look = new Runnable() {
        @Override
        public void run() {
            main.postDelayed(this, 1000);
            File f = WindowsApps.file(AppsActivity.this);
            long written = f.lastModified();  // 0 when there is none
            if (written == read || reading) return;
            reading = true;
            new Thread(() -> {
                List<WindowsApps.App> now = WindowsApps.read(f);
                main.post(() -> {
                    reading = false;
                    read = written;
                    all.clear();
                    all.addAll(now);
                    nothing.setVisibility(all.isEmpty() ? View.VISIBLE : View.GONE);
                    search.setVisibility(all.isEmpty() ? View.GONE : View.VISIBLE);
                    filter();
                });
            }, "pocketnt-apps").start();
        }
    };

    private void filter() {
        String want = search.getText().toString().trim().toLowerCase(Locale.ROOT);
        found.clear();
        for (WindowsApps.App a : all) {
            String file = a.target.substring(a.target.lastIndexOf('\\') + 1);
            if ((a.name + " " + file).toLowerCase(Locale.ROOT).contains(want)) found.add(a);
        }
        grid.notifyDataSetChanged();
    }

    private void toDesktop() {
        startActivity(new Intent(this, MainActivity.class).setAction(Intent.ACTION_MAIN).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }
}
