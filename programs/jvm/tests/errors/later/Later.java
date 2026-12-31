interface Q { String n(); default String m() { return "Q"; } }
interface S { default String m() { return "S"; } }
