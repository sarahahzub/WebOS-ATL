package com.atl.backtest;

import android.app.AlertDialog;
import android.content.DialogInterface;
import android.content.Intent;
import android.os.Bundle;
import android.view.View;
import android.widget.Button;

/** backtest A: buttons that open B (plain activity), a dialog, and C (Android 13 back callback). The driver script presses
 * OK and Back and the log says which Back handler ran how often: one Back press must close exactly one thing. */
public class MainActivity extends Base {
	Button button(String text, View.OnClickListener l) {
		Button b = new Button(this);
		b.setText(text);
		b.setTextSize(22);
		b.setOnClickListener(l);
		root.addView(b, new android.widget.LinearLayout.LayoutParams(520, 130));
		return b;
	}

	@Override
	protected void onCreate(Bundle b) {
		super.onCreate(b);
		button("Open B", new View.OnClickListener() {
			public void onClick(View v) { log("A click Open B"); startActivity(new Intent(MainActivity.this, BActivity.class)); }
		}).requestFocus();
		button("Show dialog", new View.OnClickListener() {
			public void onClick(View v) {
				log("A click Show dialog");
				AlertDialog d = new AlertDialog.Builder(MainActivity.this).setTitle("BackTest dialog").setMessage("Back closes this")
						.setPositiveButton("OK", null).create();
				d.setOnCancelListener(new DialogInterface.OnCancelListener() {
					public void onCancel(DialogInterface di) { log("A dialog canceled"); }
				});
				d.setOnDismissListener(new DialogInterface.OnDismissListener() {
					public void onDismiss(DialogInterface di) { log("A dialog dismissed"); }
				});
				d.show();
				log("A dialog shown");
			}
		});
		button("Open C", new View.OnClickListener() {
			public void onClick(View v) { log("A click Open C"); startActivity(new Intent(MainActivity.this, CActivity.class)); }
		});
		log("READY");
	}
}
