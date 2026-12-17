import android.os.Environment;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import java.io.File;
import java.nio.file.Files;
import java.util.List;

public class Check {
    public static void main(String[] args) throws Exception {
        StorageManager sm = new StorageManager();
        List<StorageVolume> list = sm.getStorageVolumes();
        System.out.println(list);
        assert list.size() == 3;
        StorageVolume p = list.get(0), a = list.get(1), b = list.get(2);
        assert p.isPrimary() && !p.isRemovable() && p.isEmulated();
        assert p.getDirectory().equals(Environment.getExternalStorageDirectory());
        assert sm.getStorageVolume(p.getDirectory()).isPrimary();
        assert a.getPath().equals("/tmp/usb/sda/sda1") && b.getPath().equals("/tmp/usb/sdb/sdb1");
        assert !a.isPrimary() && a.isRemovable() && !a.isEmulated();
        assert !a.getId().equals(b.getId());
        assert "mounted_ro".equals(Environment.getExternalStorageState(b.getDirectory()));
        File f = new File(a.getDirectory(), "sample");
        assert "mounted".equals(Environment.getStorageState(f));
        assert Environment.isExternalStorageRemovable(f) && !Environment.isExternalStorageEmulated(f);
        assert sm.getStorageVolume(new File("/tmp/usb/alias/sda1/sample")).getId().equals(a.getId());
        assert sm.getStorageVolume(new File("/tmp/usb/sda/sda10/sample")) == null;
        assert sm.getStorageVolume(new File("/tmp/usb/atl-store/apps")) == null;
        assert a.getDirectory().list().length == 0;
        Files.write(f.toPath(), new byte[]{42});
        assert Files.readAllBytes(f.toPath())[0] == 42;
        Files.delete(f.toPath());
        // Hide the mount tree from this process, then restore it without restarting ATL.
        File usb = new File("/tmp/usb"), hidden = new File("/tmp/removed");
        assert usb.renameTo(hidden);
        assert sm.getVolumeList().length == 1 && sm.getStorageVolume(f) == null;
        assert "unknown".equals(Environment.getExternalStorageState(f));
        assert hidden.renameTo(usb);
        assert sm.getVolumeList().length == 3;
        System.out.println("PASS primary, writable, read-only, aliases, exclusions, removal and rediscovery");
    }
}
