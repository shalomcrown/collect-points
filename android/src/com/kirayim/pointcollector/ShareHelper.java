package com.kirayim.pointcollector;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;

import androidx.core.content.FileProvider;

import java.io.File;

// Opens the Android share sheet for a file the app wrote to its private storage.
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
}
