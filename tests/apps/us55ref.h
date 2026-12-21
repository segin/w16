/* US55's expected values: w16's USER makes no dialog from a template
   that runs past its segment's end (Windows 3.1 faults there and ends
   the task, so there is no 3.1 run to take them from); the whole
   templates make theirs, and DialogBoxIndirect on them returns the
   dialog's EndDialog code (7). */
{"caption.create", 0}, {"caption.createp", 0},
{"item1.create", 0}, {"item1.createp", 0},
{"item1cls.create", 0}, {"item1cls.createp", 0},
{"item1text.create", 0}, {"item1text.createp", 0},
{"item1extra.create", 0}, {"item1extra.createp", 0},
{"item2text.create", 0}, {"item2text.createp", 0},
{"item2end.create", 0}, {"item2end.createp", 0},
{"font.create", 0}, {"font.createp", 0},
{"whole.create", 1}, {"whole.createp", 1}, {"whole.box", 7},
{"wholefont.create", 1}, {"wholefont.createp", 1}, {"wholefont.box", 7},
