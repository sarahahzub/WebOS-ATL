package com.atl.navtest;

import android.app.Activity;
import android.app.AlertDialog;
import android.os.Bundle;
import android.os.Handler;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.widget.*;

/** navtest: one screen per digit key (KEYCODE_0..9, then A..H). Prints "NT focus X" when the focus changes, "NT click X", so
 * navrun.sh can compare the path of the D-pad focus with Android's. */
public class MainActivity extends Activity {
	static void log(String s) { System.out.println("NT " + s); }

	/* an animated shape transforms its path in every frame: that must not use more and more memory (it leaked about 1 KB
	 * each time), and transform(matrix, out) must write out and leave the path alone */
	static void paths() {
		android.graphics.Path p = new android.graphics.Path(), out = new android.graphics.Path();
		android.graphics.Matrix m = new android.graphics.Matrix();
		m.setTranslate(5, 0);
		long before = rssKb();
		for (int i = 0; i < 30000; i++) {
			p.reset();
			p.addArc(0, 0, 10, 10, 0, 90);
			for (int j = 0; j < 40; j++)
				p.lineTo(j, j % 10);
			p.transform(m);
			p.transform(m, out);
		}
		long grown = rssKb() - before;
		android.graphics.RectF a = new android.graphics.RectF(), b = new android.graphics.RectF();
		p.computeBounds(a, true);
		out.computeBounds(b, true);
		log("paths: transformed " + (Math.round(b.left - a.left) == 5) + ", memory " + (grown < 15000 ? "stays" : "grows by " + grown + " KB"));
	}

	static long rssKb() {
		try (java.io.BufferedReader r = new java.io.BufferedReader(new java.io.FileReader("/proc/self/statm"))) {
			return Long.parseLong(r.readLine().split(" ")[1]) * 4;
		} catch (java.io.IOException e) {
			return 0;
		}
	}
	LinearLayout root;
	final Handler h = new Handler();
	String last = "";

	static String name(View v) { return v == null ? "null" : v.getTag() != null ? v.getTag().toString() : v.getClass().getSimpleName(); }

	final Runnable poll = new Runnable() { public void run() {
		String n = name(getCurrentFocus());
		if (!n.equals(last)) { last = n; log("focus " + n); }
		h.postDelayed(this, 30);
	} };

	Button b(final String t) {
		final Button b = new Button(this);
		b.setText(t); b.setTag(t);
		b.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { log("click " + t); } });
		return b;
	}
	LinearLayout row(View... vs) {
		LinearLayout l = new LinearLayout(this);
		for (View v : vs) l.addView(v, new LinearLayout.LayoutParams(300, 120));
		return l;
	}
	void add(View v) { root.addView(v, new LinearLayout.LayoutParams(-2, -2)); }

	protected void onCreate(Bundle s) {
		super.onCreate(s);
		paths();
		root = new LinearLayout(this); root.setOrientation(1);
		setContentView(root);
		texts(0, 0);
	}

	/* paints and text layouts that nobody uses any more give their native memory back (they never did: 2 KB each) */
	void texts(final int round, final long first) {
		for (int i = 0; i < 6000; i++)
			new android.text.StaticLayout("some text " + i, new android.text.TextPaint(), 500, android.text.Layout.Alignment.ALIGN_NORMAL, 1, 0, false).getHeight();
		System.gc();
		System.runFinalization();
		h.postDelayed(new Runnable() { public void run() {
			if (round < 3) {
				texts(round + 1, round == 0 ? rssKb() : first);
				return;
			}
			long grown = rssKb() - first;
			log("texts: memory " + (grown < 15000 ? "stays" : "grows by " + grown + " KB"));
			screen(0);
			h.post(poll);
			log("READY");
		} }, 400);
	}

	public boolean onKeyDown(int code, KeyEvent e) {
		if (code >= KeyEvent.KEYCODE_0 && code <= KeyEvent.KEYCODE_9) { screen(code - KeyEvent.KEYCODE_0); return true; }
		if (code >= KeyEvent.KEYCODE_A && code <= KeyEvent.KEYCODE_H) { screen(code - KeyEvent.KEYCODE_A + 10); return true; }
		return super.onKeyDown(code, e);
	}

	public void onBackPressed() { log("back"); }

	void screen(int n) {
		root.removeAllViews();
		log("screen " + n);
		switch (n) {
			case 17: root.addView(new Rows(this), new LinearLayout.LayoutParams(800, 500)); break;
			case 0: add(row(b("A1"), b("A2"), b("A3"))); add(row(b("B1"), b("B2"), b("B3"))); add(row(b("C1"), b("C2"), b("C3"))); break;
			case 1: case 2: case 3: { // OK on a button removes / disables / hides it
				final int k = n;
				for (int r = 0; r < 3; r++) {
					Button[] bs = new Button[3];
					for (int c = 0; c < 3; c++) {
						final Button x = bs[c] = b("" + (char)('A' + r) + (c + 1));
						x.setOnClickListener(new View.OnClickListener() { public void onClick(View v) {
							log("click " + name(x));
							if (k == 1) ((ViewGroup)x.getParent()).removeView(x);
							else if (k == 2) x.setEnabled(false);
							else x.setVisibility(View.INVISIBLE);
						} });
					}
					add(row(bs));
				}
				break;
			}
			case 4: { // list with a header button
				add(b("TOP"));
				ListView l = new ListView(this); l.setTag("LIST");
				final String[] items = new String[40];
				for (int i = 0; i < 40; i++) items[i] = "item" + i;
				l.setAdapter(new BaseAdapter() {
					public int getCount() { return items.length; } public Object getItem(int i) { return items[i]; } public long getItemId(int i) { return i; }
					public View getView(int i, View c, ViewGroup p) { TextView t = c instanceof TextView ? (TextView)c : new TextView(MainActivity.this); t.setText(items[i]); t.setTag(items[i]); t.setMinHeight(90); return t; }
				});
				l.setOnItemClickListener(new AdapterView.OnItemClickListener() { public void onItemClick(AdapterView<?> a, View v, int p, long id) { log("item " + p); } });
				l.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() { public void onItemSelected(AdapterView<?> a, View v, int p, long id) { log("selected " + p); } public void onNothingSelected(AdapterView<?> a) { log("selected none"); } });
				root.addView(l, new LinearLayout.LayoutParams(900, 700));
				add(b("BOTTOM"));
				break;
			}
			case 5: { // a form
				final EditText u = new EditText(this), p = new EditText(this);
				u.setTag("USER"); p.setTag("PASS"); u.setSingleLine(true); p.setSingleLine(true);
				u.setImeOptions(EditorInfo.IME_ACTION_NEXT); p.setImeOptions(EditorInfo.IME_ACTION_DONE);
				root.addView(u, new LinearLayout.LayoutParams(600, 100)); root.addView(p, new LinearLayout.LayoutParams(600, 100));
				CheckBox c = new CheckBox(this); c.setText("remember"); c.setTag("CHECK"); add(c);
				c.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean v) { log("checked " + v); } });
				add(b("LOGIN"));
				break;
			}
			case 6: { // a horizontal row longer than the screen
				HorizontalScrollView hs = new HorizontalScrollView(this); LinearLayout l = new LinearLayout(this);
				for (int i = 0; i < 14; i++) l.addView(b("H" + i), new LinearLayout.LayoutParams(300, 120));
				hs.addView(l); root.addView(hs, new LinearLayout.LayoutParams(-1, 140)); add(b("UNDER"));
				break;
			}
			case 7: { // widgets that use arrows
				SeekBar sb = new SeekBar(this); sb.setMax(20); sb.setProgress(10); sb.setTag("SEEK");
				sb.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() { public void onProgressChanged(SeekBar x, int v, boolean u) { log("seek " + v + " user=" + u); } public void onStartTrackingTouch(SeekBar x) {} public void onStopTrackingTouch(SeekBar x) {} });
				add(row(b("T1"))); root.addView(sb, new LinearLayout.LayoutParams(800, 80));
				Spinner sp = new Spinner(this); sp.setTag("SPIN");
				ArrayAdapter<String> ad = new ArrayAdapter<String>(this, android.R.layout.simple_spinner_item, new String[] {"one", "two", "three"});
				ad.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item); sp.setAdapter(ad);
				sp.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() { public void onItemSelected(AdapterView<?> a, View v, int p, long id) { log("spin " + p + " view=" + (v != null) + " sel=" + a.getSelectedItem()); } public void onNothingSelected(AdapterView<?> a) {} });
				root.addView(sp, new LinearLayout.LayoutParams(500, 100));
				RadioGroup g = new RadioGroup(this); for (int i = 0; i < 3; i++) { RadioButton r = new RadioButton(this); r.setText("r" + i); r.setTag("R" + i); r.setId(100 + i); g.addView(r); }
				g.setOnCheckedChangeListener(new RadioGroup.OnCheckedChangeListener() { public void onCheckedChanged(RadioGroup x, int id) { log("radio " + (id - 100)); } });
				add(g); Switch sw = new Switch(this); sw.setTag("SWITCH"); add(sw); add(row(b("T2")));
				break;
			}
			case 8: { // dialogs
				final Button d = b("DLG"), li = b("DLIST"); add(b("X0")); add(d); add(li);
				d.setOnClickListener(new View.OnClickListener() { public void onClick(View v) {
					new AlertDialog.Builder(MainActivity.this).setTitle("t").setMessage("m")
						.setPositiveButton("yes", new android.content.DialogInterface.OnClickListener() { public void onClick(android.content.DialogInterface x, int w) { log("dialog yes"); } })
						.setNegativeButton("no", new android.content.DialogInterface.OnClickListener() { public void onClick(android.content.DialogInterface x, int w) { log("dialog no"); } }).show();
				} });
				li.setOnClickListener(new View.OnClickListener() { public void onClick(View v) {
					new AlertDialog.Builder(MainActivity.this).setTitle("t").setItems(new String[] {"i0", "i1", "i2"}, new android.content.DialogInterface.OnClickListener() { public void onClick(android.content.DialogInterface x, int w) { log("dialog item " + w); } }).show();
				} });
				break;
			}
			case 9: { // nextFocus ids and a gap: A -> (right) C by id, not B
				Button a = b("A"), x = b("B"), c = b("C"); a.setId(201); x.setId(202); c.setId(203); a.setNextFocusRightId(203); c.setNextFocusLeftId(201); a.setNextFocusDownId(203);
				add(row(a, x, c)); add(row(b("D"), b("E"), b("F")));
				break;
			}
			case 10: { // text taller than the screen between two buttons
				ScrollView sv = new ScrollView(this); sv.setTag("SCROLL"); LinearLayout l = new LinearLayout(this); l.setOrientation(1);
				l.addView(b("FIRST")); TextView t = new TextView(this); StringBuilder x = new StringBuilder(); for (int i = 0; i < 90; i++) x.append("line ").append(i).append('\n'); t.setText(x); l.addView(t); l.addView(b("LAST"));
				sv.addView(l); root.addView(sv, new LinearLayout.LayoutParams(900, 900));
				break;
			}
			case 11: { // a loading screen without a target, replaced after 1.5 s
				final TextView t = new TextView(this); t.setText("loading"); add(t);
				h.postDelayed(new Runnable() { public void run() { root.removeAllViews(); add(row(b("N1"), b("N2"))); add(row(b("N3"), b("N4"))); log("content"); } }, 1500);
				break;
			}
			case 12: { // OK replaces the whole content (a page change)
				Button x = b("GO"); x.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { log("click GO"); root.removeAllViews(); add(row(b("P1"), b("P2"))); add(row(b("P3"), b("P4"))); } });
				add(row(b("Z1"), b("Z2"))); add(x);
				break;
			}
			case 13: { // popup menu
				final Button x = b("MENU"); x.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { PopupMenu m = new PopupMenu(MainActivity.this, x); for (int i = 0; i < 3; i++) m.getMenu().add(0, i, i, "m" + i); m.setOnMenuItemClickListener(new PopupMenu.OnMenuItemClickListener() { public boolean onMenuItemClick(android.view.MenuItem i) { log("menu " + i.getItemId()); return true; } }); m.show(); } });
				add(b("M0")); add(x); add(b("M1"));
				break;
			}
			case 14: { // a grid
				GridView g = new GridView(this); g.setNumColumns(4); g.setTag("GRID");
				g.setAdapter(new BaseAdapter() { public int getCount() { return 30; } public Object getItem(int i) { return i; } public long getItemId(int i) { return i; }
					public View getView(int i, View c, ViewGroup p) { TextView t = c instanceof TextView ? (TextView)c : new TextView(MainActivity.this); t.setText("g" + i); t.setTag("g" + i); t.setMinHeight(200); return t; } });
				g.setOnItemClickListener(new AdapterView.OnItemClickListener() { public void onItemClick(AdapterView<?> a, View v, int p, long id) { log("grid " + p); } });
				g.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() { public void onItemSelected(AdapterView<?> a, View v, int p, long id) { log("selected " + p); } public void onNothingSelected(AdapterView<?> a) { log("selected none"); } });
				add(b("GTOP")); root.addView(g, new LinearLayout.LayoutParams(1600, 700)); add(b("GBOT"));
				break;
			}
			case 15: { // long click
				Button x = b("LONG"); x.setOnLongClickListener(new View.OnLongClickListener() { public boolean onLongClick(View v) { log("long LONG"); return true; } }); add(x); add(b("L2"));
				break;
			}
			case 16: { // widgets of a layout: android:entries, a card with stars, a long bar whose listener sets it, a disabled choice
				getLayoutInflater().inflate(R.layout.widgets, root);
				AdapterView.OnItemSelectedListener sel = new AdapterView.OnItemSelectedListener() { public void onItemSelected(AdapterView<?> a, View v, int p, long id) { log(name(a) + " " + p + " " + a.getSelectedItem()); } public void onNothingSelected(AdapterView<?> a) {} };
				Spinner e = (Spinner)findViewById(R.id.entries), o = (Spinner)findViewById(R.id.off); e.setTag("ENTRIES"); o.setTag("OFF");
				e.setOnItemSelectedListener(sel); o.setOnItemSelectedListener(sel);
				o.setAdapter(new ArrayAdapter<String>(this, android.R.layout.simple_spinner_item, new String[] {"o0", "o1", "o2"}) { public boolean areAllItemsEnabled() { return false; } public boolean isEnabled(int i) { return i != 1; } });
				View card = findViewById(R.id.card); card.setTag("CARD"); findViewById(R.id.stars).setTag("STARS");
				card.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { log("click CARD"); } });
				SeekBar big = (SeekBar)findViewById(R.id.big); big.setTag("BIG"); big.setMax(40000020); big.setProgress(20000001);
				big.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() { int depth; public void onProgressChanged(SeekBar x, int v, boolean u) { log("big " + v + " get=" + x.getProgress() + " user=" + u); if (++depth < 5) x.setProgress(v); depth--; } public void onStartTrackingTouch(SeekBar x) {} public void onStopTrackingTouch(SeekBar x) {} });
				break;
			}
		}
	}

	/** five rows with a focus of their own inside one view, as Jetpack Compose has them; OK rebuilds the row: the focus is dropped;
	 *  RIGHT: another page, whose rows are elsewhere; LEFT: a player that has hidden its controls and has the focus itself, LEFT
	 *  again: nothing in it has the focus, and once more: the list. It acts on the up of a key, and only the keys pressed may reach it */
	static class Rows extends View {
		int sel = -1, x = 100, w = 600, player;
		Rows(android.content.Context c) { super(c); setTag("rows"); setFocusable(true); setFocusableInTouchMode(true); }
		public boolean requestFocus(int d, android.graphics.Rect from) {
			if (isFocused()) return true;
			if (sel < 0) sel = 0;
			return super.requestFocus(d, from);
		}
		public void clearFocus() { sel = -1; super.clearFocus(); }
		public void getFocusedRect(android.graphics.Rect r) {
			if (player == 1) r.set(0, 0, getWidth(), getHeight());
			else if (sel < 0) super.getFocusedRect(r); else r.set(x, sel * 100, x + w, sel * 100 + 100);
		}
		public boolean dispatchKeyEvent(KeyEvent e) {
			int c = e.getKeyCode(), old = sel;
			boolean down = e.getAction() == KeyEvent.ACTION_DOWN;
			if (c == KeyEvent.KEYCODE_DPAD_LEFT) {
				if (!down) { player = (player + 1) % 3; log("player " + player); sel = -1; clearFocus(); }
				return true;
			}
			if (player > 0) {
				if (!down) log("player key " + c);
				return !down;
			}
			if (c == KeyEvent.KEYCODE_DPAD_DOWN && down) sel = Math.min(4, sel + 1);
			else if (c == KeyEvent.KEYCODE_DPAD_UP && down) sel = Math.max(0, sel - 1);
			else if ((c == KeyEvent.KEYCODE_DPAD_CENTER || c == KeyEvent.KEYCODE_ENTER) && sel >= 0) {
				if (!down) { log("click row " + sel); sel = -1; clearFocus(); }
				return true;
			}
			else if (c == KeyEvent.KEYCODE_DPAD_RIGHT && down) { sel = -1; x = 705; w = 90; clearFocus(); return true; }
			return sel != old;
		}
	}
}
