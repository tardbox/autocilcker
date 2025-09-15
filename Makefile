make:
	clang -o autocilcker main.c `pkg-config --cflags --libs gtk4`

format:
	clang-format -i main.c