"""File panel, tabs, folder picker and multi-file build test for the IDE.

    python tests/ide/files_test.py [ide.narm]
"""
import sys

from session import Session

MAIN = '#include "console.h"\n#include "util.h"\n\nint main()\n{\n    con_init();\n    con_int(twice(21));\n    return twice(3);\n}\n'
UTIL = 'int twice(int x)\n{\n    return x * 2;\n}\n'
OTHER = 'int main() { return 7; }\n'
s = Session('files', sys.argv[1] if len(sys.argv) > 1 else None)


def project():
    s.file('proj/main.c', MAIN)
    s.file('proj/util.h', UTIL)
    s.file('proj/Other.c', OTHER)
    s.file('proj/README.md', 'notes\n')
    s.file('proj/image.bin', b'ab\0\1\2')
    s.file('proj/src/deep/z.h', 'int z;\n')
    s.file('proj/src/a.c', 'int a;\n')
    s.file('proj/docs/b.txt', 'b\n')


def at(col, row):
    return '%d %d' % (col * 8 + 4, row * 16 + 8)


# ---- 1. pick a folder, browse it, tabs and previews, with the keyboard ----
project()
s.run(['wait 6', 'screen start',
       'key F6', 'wait 6', 'type p', 'key ENTER', 'wait 6', 'screen pick', 'key F6', 'wait 6', 'screen folder',
       # open src and src/deep, then close src
       'type s', 'key RIGHT', 'wait 6', 'key DOWN', 'key RIGHT', 'wait 6', 'screen tree',
       'key LEFT', 'key LEFT', 'key LEFT', 'wait 6', 'screen closed',
       # previews replace each other; Enter keeps a tab
       'type m', 'key SPACE', 'wait 2', 'screen prev1', 'type u', 'key SPACE', 'wait 2', 'screen prev2',
       'type o', 'key ENTER', 'wait 2', 'screen kept',
       # a binary file is refused and nothing else changes
       'key F4', 'type i', 'key SPACE', 'wait 2', 'screen binary', 'key ESC',
       'key Q ctrl', 'wait 5'])
S = s.screens
s.equal(S['start'].panel()[:3], ['v sd:/', '> ide', '> proj'], 'first start: the root of the drive')
s.equal(S['start'].tabs(), 'untitled.c x', 'first start: the template')
s.equal(S['pick'].row(1).strip(), 'sd:/proj', 'the picker went into proj')
s.equal([S['pick'].row(r).strip() for r in range(3, 10)],
        ['[ Open this folder ]', '..       up one folder', 'sd:/      SD card', 'flash:/   internal flash', 'docs/', 'src/', ''],
        'the picker lists folders only')
top = ['v proj', '> docs', '> src', '  image.bin', '  main.c', '  Other.c', '  README.md', '  util.h', '']
s.equal(S['folder'].panel()[:9], top, 'the folder: folders first, then files by name')
s.equal(S['tree'].panel()[:7], ['v proj', '> docs', 'v src', ' v deep', '    z.h', '   a.c', '  image.bin'], 'open subfolders')
s.equal(S['closed'].panel()[:9], top, 'closed again')
s.equal(S['prev1'].tabs(), 'main.c x', 'a preview takes the unused template\'s tab')
s.equal(S['prev2'].tabs(), 'util.h x', 'the next preview takes its tab')
s.equal(S['prev2'].text()[0], 'int twice(int x)', 'the preview shows the file')
s.equal(S['kept'].tabs(), 'Other.c x', 'Enter')
s.equal(S['binary'].message(), 'sd:/proj/image.bin is not a text file.', 'a binary file is refused')
s.equal(S['binary'].text()[0], OTHER.strip(), 'the editor still shows the old file')
s.equal(s.code, 0, 'quit without a question: nothing was edited')
s.equal(s.file('ide/last.txt'), 'sd:/proj/Other.c\nfolder sd:/proj\npanel 22 1\ntab sd:/proj/Other.c\n', 'the session file')

# ---- 2. edits stay while other files are shown; a build saves them all; F8 ----
project()
s.file('ide/last.txt', 'sd:/proj/main.c\nfolder sd:/proj\npanel 22 1\ntab sd:/proj/main.c\n')
s.run(['wait 6', 'screen r_start',
       'key END ctrl', 'type // end of main\\n', 'key HOME ctrl', 'key DOWN', 'key DOWN', 'key DOWN', 'key DOWN',
       # util.h by one click, edited: it keeps its tab
       'click ' + at(5, 8), 'wait 2', 'key DOWN', 'key DOWN', 'key END', 'type  bad + 1;', 'wait 2', 'screen r_two',
       # README.md on top as a preview, then back to main.c by its tab
       'click ' + at(5, 7), 'wait 2', 'screen r_three', 'click ' + at(24, 0), 'wait 2', 'screen r_back',
       # build main.c: util.h is saved too, and its error is reported; F8 goes there
       'key F7', 'wait 4', 'screen r_error', 'key F8', 'wait 2', 'screen r_f8',
       # fix it (the unsaved fix must be used), build main.c from its tab and run it
       'key END'] + ['key BKSP'] * 10 + ['type  + 100;',
       'key PGUP ctrl', 'wait 2', 'key F5', 'wait 4', 'screen r_ran',
       # now show Other.c (below main.narm by now) and build: the file shown is the one built
       'click ' + at(5, 7), 'wait 2', 'screen r_other', 'key F7', 'wait 4', 'screen r_built',
       'key Q ctrl', 'wait 5'])
s.equal(S['r_start'].tabs(), 'main.c x', 'restored')
s.equal(S['r_two'].tabs(), 'main.c*  util.h* x', 'two edited files')
s.check(S['r_two'].panel()[4] == ' *main.c' and S['r_two'].panel()[7] == ' *util.h', 'marks in the panel', S['r_two'].dump())
s.equal(S['r_three'].tabs(), 'main.c*  util.h*  README.md x', 'a third file')
s.equal(S['r_back'].row(29)[:22].rstrip(), ' Ln 5/11 Col 1', 'the cursor is where it was')
s.equal(S['r_back'].text()[9], '// end of main', 'the unsaved text is still there')
s.check(S['r_error'].message().startswith('F8: /proj/util.h:3: '), 'the error is in util.h', S['r_error'].message())
s.equal(S['r_error'].tabs(), 'main.c x  util.h  README.md', 'a build saves everything and stays on the file')
s.equal(S['r_f8'].row(29)[:22].rstrip(), ' Ln 3/5 Col 1', 'F8 goes to the line')
s.equal(S['r_f8'].tabs(), 'main.c  util.h x  README.md', 'F8 shows the file')
s.check(S['r_f8'].message().startswith('Line 3: '), 'F8 repeats the message', S['r_f8'].message())
s.equal(S['r_ran'].message(), 'Program finished.', 'it ran')
s.check('child /proj/main.narm exited with 106' in s.out, 'the program was built with the fixed header', s.out)
s.equal(S['r_other'].text()[0], OTHER.strip(), 'Other.c is shown')
s.check(S['r_built'].message().startswith('Built /proj/Other.narm:'), 'F7 builds the file shown', S['r_built'].message())
s.check('  Other.narm' in S['r_built'].panel() and '  main.narm' in S['r_built'].panel(), 'the images are listed', S['r_built'].dump())
s.equal(s.file('proj/main.c'), MAIN + '// end of main\n', 'main.c saved')
s.equal(s.file('proj/util.h'), UTIL.replace('* 2;', '* 2 + 100;'), 'util.h saved')

# ---- 3. closing, quitting with changes, double click, panel edge, hiding ----
project()
for f in ('main.narm', 'Other.narm'):
    (s.R / 'proj' / f).unlink(missing_ok=True)
s.file('ide/last.txt', 'sd:/proj/main.c\nfolder sd:/proj\npanel 22 1\ntab sd:/proj/util.h\ntab sd:/proj/main.c\n')
s.run(['wait 6', 'screen c_start',
       'dclick ' + at(5, 7), 'wait 2', 'click ' + at(5, 6), 'wait 2', 'screen c_dbl',
       'type X', 'key W ctrl', 'type n', 'wait 2', 'screen c_closed',
       'key TAB ctrl', 'wait 2', 'screen c_next', 'type Y', 'key PGDN ctrl', 'type Z',
       'drag %s %s' % (at(21, 10), at(29, 10)), 'wait 2', 'screen c_wide',
       'key E ctrl', 'wait 2', 'screen c_hidden', 'key F4', 'wait 2', 'screen c_shown', 'key ESC',
       # quit: discard the first, cancel at the second: both are still there
       'key Q ctrl', 'type n', 'key ESC', 'wait 2', 'screen c_cancel',
       'key Q ctrl', 'type n', 'type y', 'wait 5'])
s.equal(S['c_start'].tabs(), 'util.h  main.c x', 'tabs restored in order')
s.equal(S['c_dbl'].tabs(), 'util.h  main.c  README.md  Other.c x', 'a double click keeps the tab')
s.equal(S['c_closed'].tabs(), 'util.h  main.c  README.md x', 'Ctrl+W')
s.equal(S['c_next'].tabs(), 'util.h x  main.c  README.md', 'Ctrl+Tab goes round')
s.equal(S['c_wide'].tabs(30), 'util.h*  main.c* x  README.md', 'the panel is 30 columns wide')
s.equal(S['c_wide'].text(30)[0], 'Z' + MAIN.split('\n')[0], 'and the text moved')
s.equal(S['c_hidden'].row(1)[6:].rstrip(), 'Z' + MAIN.split('\n')[0], 'Ctrl+E hides the panel')
s.equal(S['c_shown'].panel(30)[0], 'v proj', 'F4 shows it')
s.equal(S['c_cancel'].tabs(30), 'util.h*  main.c* x  README.md', 'a cancelled quit loses nothing')
s.equal(s.file('proj/util.h'), UTIL, 'util.h: changes dropped')
s.equal(s.file('proj/main.c'), 'Z' + MAIN, 'main.c: saved on quit')
s.equal(s.file('proj/Other.c'), OTHER, 'Other.c: changes dropped')

# ---- 4. a big folder, files appearing and going, no folder, save as ----
project()
for i in range(700):
    s.file('big/f%03d.txt' % (i * 11 % 700), 'x\n')
s.file('ide/last.txt', 'sd:/proj/main.c\nfolder sd:/big\n')
s.run(['wait 1500', 'screen b_top', 'key F4', 'key END', 'wait 2', 'screen b_end', 'key HOME',
       'wheel 5 %s' % at(5, 5), 'wait 2', 'screen b_wheel', 'key ESC',
       'key N ctrl', 'key F2', 'type new.c\\n', 'wait 3', 'key F4', 'key END', 'wait 2', 'screen b_new', 'key ESC',
       'key Q ctrl', 'wait 5'])
s.equal(S['b_top'].panel()[:4], ['v big', '  f000.txt', '  f001.txt', '  f002.txt'], 'a big folder, sorted')
s.equal(S['b_end'].panel()[-2:], ['  f698.txt', '  f699.txt'], 'its end')
s.equal(S['b_wheel'].panel()[0], '  f014.txt', 'the wheel scrolls the panel')
s.equal(S['b_new'].panel()[-2:], ['  f699.txt', '  new.c'], 'a new file is saved in the folder and listed')
s.check(s.file('big/new.c').startswith('#include "console.h"'), 'new.c saved')

s.file('gone/a.txt', 'a\n')
s.file('gone/b.txt', 'b\n')
# the program deletes b.txt and makes c.txt and d/
s.file('gone/p.c', 'int main() { narm_file_delete("/gone/b.txt", 1); narm_file_create("/gone/c.txt", 1);\n'
                   '    narm_dir_make("/gone/d", 1); return 0; }\n')
s.file('ide/last.txt', 'sd:/gone/p.c\n')
s.run(['wait 10', 'screen g_before', 'key F5', 'wait 20', 'screen g_after', 'key Q ctrl', 'wait 5'])
s.equal(S['g_before'].panel()[:5], ['v gone', '  a.txt', '  b.txt', '  p.c', ''], 'the folder of the last file')
s.equal(S['g_after'].panel()[:7], ['v gone', '> d', '  a.txt', '  c.txt', '  p.c', '  p.narm', ''], 'read again after a run')

s.file('ide/last.txt', 'sd:/nothing/there.c\nfolder sd:/nothing\n')
s.run(['wait 10', 'screen n_none', 'key F3'] + ['key BKSP'] * 22 + ['type sd:/proj\\n', 'wait 10', 'screen n_dir', 'key Q ctrl', 'wait 5'])
s.equal(S['n_none'].panel()[:2], ['v nothing', '  (empty)'], 'a missing folder')
s.equal(S['n_dir'].panel()[:2], ['v proj', '> docs'], 'F3 with a folder opens it')

# ---- 5. a header in another folder, reached with ".."; its error ----
s.file('multi/lib/deep/part.h', '#include "../../lib/./num.h"\n')
s.file('multi/lib/num.h', 'int num() { return 11 }\n')
s.file('multi/app/m.c', '#include "../lib/deep/part.h"\nint main() { return num(); }\n')
s.file('ide/last.txt', 'sd:/multi/app/m.c\nfolder sd:/multi\n')
s.run(['wait 10', 'key F7', 'wait 5', 'screen d_err', 'key F8', 'wait 2', 'screen d_f8', 'key END', 'key LEFT', 'key LEFT', 'type ;',
       'key PGUP ctrl', 'key F5', 'wait 5', 'screen d_ran', 'key Q ctrl', 'wait 5'])
s.check(S['d_err'].message().startswith('F8: /multi/lib/num.h:1: '), 'the path is resolved', S['d_err'].message())
s.equal(S['d_f8'].tabs(), 'm.c  num.h x', 'F8 opens the header')
s.check('child /multi/app/m.narm exited with 11' in s.out, 'built and run', s.out[-600:])
s.done()
