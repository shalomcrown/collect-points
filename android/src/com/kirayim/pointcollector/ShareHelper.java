package com.kirayim.pointcollector;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;

import androidx.core.content.FileProvider;

import java.io.File;
import java.util.ArrayList;

// Opens the Android share sheet for file(s) the app wrote to its private storage.
public final class ShareHelper {
    private ShareHelper() {}

    // The FileProvider authority matches the one Qt declares in AndroidManifest.xml.
    public static void shareFile(Activity activity, String path, String mimeType, String title) {
        Uri uri = FileProvider.getUriForFile(activity, activity.getPackageName() + ".qtprovider", new File(path));

        Intent send = new Intent(Intent.ACTION_SEND);
        send.setType(mimeType);
        send.putExtra(Intent.EXTRA_STREAM, uri);
        send.putExtra(Intent.EXTRA_SUBJECT, title);
        send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);

        activity.startActivity(Intent.createChooser(send, title));
    }

    public static void shareFiles(Activity activity, String[] paths, String mimeType, String title) {
        if (paths == null || paths.length == 0) {
            return;
        }
        if (paths.length == 1) {
            shareFile(activity, paths[0], mimeType, title);
            return;
        }
        ArrayList<Uri> uris = new ArrayList<>();
        String authority = activity.getPackageName() + ".qtprovider";
        for (String path : paths) {
            uris.add(FileProvider.getUriForFile(activity, authority, new File(path)));
        }
        Intent send = new Intent(Intent.ACTION_SEND_MULTIPLE);
        send.setType(mimeType);
        send.putParcelableArrayListExtra(Intent.EXTRA_STREAM, uris);
        send.putExtra(Intent.EXTRA_SUBJECT, title);
        send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);

        activity.startActivity(Intent.createChooser(send, title));
    }
}
