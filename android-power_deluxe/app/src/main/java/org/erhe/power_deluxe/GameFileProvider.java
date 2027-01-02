package org.erhe.power_deluxe;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import android.util.Log;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

// Lends the saved games that are sent to another program: only the files of one directory of the cache, only for reading
public class GameFileProvider extends ContentProvider {
    private static final String DIRECTORY        = "shared_games";
    private static final long   KEPT_COPY_MILLIS = 24L * 60L * 60L * 1000L; // a mail program may still read it after a restart

    // One copy at a time: the earlier ones go
    static Uri share(Context context, File file) throws IOException {
        File directory = new File(context.getCacheDir(), DIRECTORY);
        removeCopies(context, Long.MAX_VALUE);
        Files.createDirectories(directory.toPath());
        Files.copy(file.toPath(), new File(directory, file.getName()).toPath(), StandardCopyOption.REPLACE_EXISTING);
        return new Uri.Builder().scheme("content").authority(context.getPackageName() + ".games").appendPath(file.getName()).build();
    }

    static void removeOldCopies(Context context) {
        removeCopies(context, System.currentTimeMillis() - KEPT_COPY_MILLIS);
    }

    static void removeCopy(Context context, String name) {
        delete(new File(new File(context.getCacheDir(), DIRECTORY), name));
    }

    private static void removeCopies(Context context, long modifiedBefore) {
        File[] files = new File(context.getCacheDir(), DIRECTORY).listFiles();
        if (files == null) {
            return; // nothing was shared yet
        }
        for (File file : files) {
            if (file.lastModified() < modifiedBefore) {
                delete(file);
            }
        }
    }

    private static void delete(File file) {
        if (file.exists() && !file.delete()) {
            Log.w("erhe", "A shared copy of a game could not be removed: " + file);
        }
    }

    private File find(Uri uri) throws FileNotFoundException {
        String name = uri.getLastPathSegment();
        File   file = (name == null) ? null : new File(new File(getContext().getCacheDir(), DIRECTORY), name);
        if ((file == null) || name.contains("/") || name.startsWith(".") || !file.isFile()) {
            throw new FileNotFoundException(uri.toString());
        }
        return file;
    }

    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        if (!"r".equals(mode)) {
            throw new FileNotFoundException("read only");
        }
        return ParcelFileDescriptor.open(find(uri), ParcelFileDescriptor.MODE_READ_ONLY);
    }

    // The mail program asks for the name and the size of the attachment
    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] selectionArgs, String sortOrder) {
        File file;
        try {
            file = find(uri);
        } catch (FileNotFoundException e) {
            return null;
        }
        String[] columns = (projection != null) ? projection : new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        Object[] values  = new Object[columns.length];
        for (int i = 0; i < columns.length; ++i) {
            values[i] = OpenableColumns.DISPLAY_NAME.equals(columns[i]) ? file.getName()
                : OpenableColumns.SIZE.equals(columns[i]) ? Long.valueOf(file.length()) : null;
        }
        MatrixCursor cursor = new MatrixCursor(columns, 1);
        cursor.addRow(values);
        return cursor;
    }

    @Override
    public String getType(Uri uri) {
        return "application/octet-stream";
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        return null;
    }

    @Override
    public int delete(Uri uri, String selection, String[] selectionArgs) {
        return 0;
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
        return 0;
    }
}
