# === 설정 ===
TARGET := slang_code
SRC := $(wildcard *.cpp)
OBJ := $(SRC:.cpp=.o)

# slang 설치 경로
SLANG_DIR := ~/Data/Jangho/SA_project/slang
INCLUDES := -I $(SLANG_DIR)/include \
            -I $(SLANG_DIR)/build/source \
            -I $(SLANG_DIR)/external \
            -I $(SLANG_DIR)/build/_deps/fmt-src/include

LIBS := -L $(SLANG_DIR)/build/lib -lsvlang -lfmt -lmimalloc -pthread -lrt -latomic

CXX := g++
CXXFLAGS := -std=c++20 -DSLANG_BOOST_SINGLE_HEADER $(INCLUDES)

# === 규칙 ===
$(TARGET): $(OBJ)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LIBS)

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

.PHONY: clean
clean:
	rm -f $(OBJ) $(TARGET)
