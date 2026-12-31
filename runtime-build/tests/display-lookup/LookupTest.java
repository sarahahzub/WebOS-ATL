// SPDX-License-Identifier: GPL-3.0-only
import android.hardware.display.DisplayManager;
import android.hardware.display.DisplayManagerGlobal;
import android.view.Display;

public final class LookupTest {
    public static void main(String[] args) {
        boolean baseline = args[0].equals("baseline");
        DisplayManager manager = new DisplayManager();
        int[] ids = DisplayManagerGlobal.getInstance().getDisplayIds();
        assert ids.length == 1 && ids[0] == 0;
        Display[] visible = manager.getDisplays();
        assert visible.length == 1 && visible[0].getDisplayId() == ids[0];
        assert manager.getDisplays(null).length == 1;
        assert manager.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION).length == 0;
        assert manager.getDisplay(ids[0]).getDisplayId() == ids[0];
        int aliases = 0;
        for (int id : new int[]{-1, 1, 2, Integer.MIN_VALUE, Integer.MAX_VALUE}) {
            Display result = manager.getDisplay(id);
            if (result != null) {
                assert result.getDisplayId() == ids[0];
                aliases++;
            }
        }
        assert aliases == (baseline ? 5 : 0);
        assert manager.getDisplay(0).getDisplayId() == 0;
        System.out.println("PASS " + args[0] + " aliases=" + aliases + " built-in=1 presentations=0");
    }
}
