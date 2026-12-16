#!/usr/bin/env python3
"""Pin Android document writes to explicit write-and-truncate mode.

JUCE 8.0.12 uses ContentResolver.openOutputStream(Uri), whose implicit `w`
mode may retain trailing bytes on some providers. File-backed AndroidDocument
streams already truncate. Match those semantics for content:// streams too.
Android also reports Java EOF (-1) through a JUCE InputStream. Translate clean
EOF to JUCE EOF (0), keeping JNI read exceptions distinguishable as errors.
"""
from pathlib import Path
import sys

SIGNATURE_BEFORE = 'METHOD (openOutputStream,              "openOutputStream",             "(Landroid/net/Uri;)Ljava/io/OutputStream;")'
SIGNATURE_AFTER = 'METHOD (openOutputStream,              "openOutputStream",             "(Landroid/net/Uri;Ljava/lang/String;)Ljava/io/OutputStream;")'
CALL_BEFORE = '''        return LocalRef<jobject> (env->CallObjectMethod (contentResolver.get(),
                                                         kind == StreamKind::input ? ContentResolver.openInputStream
                                                                                   : ContentResolver.openOutputStream,
                                                         uri.get()));'''
CALL_AFTER = '''        if (kind == StreamKind::input)
            return LocalRef<jobject> (env->CallObjectMethod (contentResolver.get(),
                                                           ContentResolver.openInputStream, uri.get()));

        // APEX: explicit truncate; implicit "w" is provider-dependent.
        return LocalRef<jobject> (env->CallObjectMethod (contentResolver.get(),
                                                       ContentResolver.openOutputStream,
                                                       uri.get(), javaString ("wt").get()));'''


EOF_BEFORE = """        if (jniCheckHasExceptionOccurredAndClear() || result == -1)
        {
            exhausted = true;
            return -1;
        }"""
EOF_AFTER = """        if (jniCheckHasExceptionOccurredAndClear())
        {
            exhausted = true;
            return -1;
        }

        if (result == -1)
        {
            exhausted = true;
            return 0; // Java EOF is -1; JUCE InputStream consumers expect zero.
        }"""
EDITS = ((SIGNATURE_BEFORE, SIGNATURE_AFTER), (CALL_BEFORE, CALL_AFTER), (EOF_BEFORE, EOF_AFTER))


def patch(source: str) -> str:
    for before, after in EDITS:
        if source.count(after) == 1 and before not in source:
            continue
        if source.count(before) != 1 or after in source:
            raise ValueError("Unexpected JUCE document stream implementation; refusing an ambiguous patch")
        source = source.replace(before, after)
    return source


def main() -> None:
    path = Path(sys.argv[1]) / "modules/juce_core/native/juce_Files_android.cpp"
    source = path.read_text(encoding="utf-8")
    updated = patch(source)
    if source != updated:
        path.write_text(updated, encoding="utf-8")
    print("Android content URI writes: explicit wt mode verified; clean Java EOF normalized")


if __name__ == "__main__":
    main()
