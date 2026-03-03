#include "iostream"
#include "Doubao.hpp"
#include "portaudio.h"
#include <unistd.h>
int main(int argc,char **argv){
    konodoki::Doubao doubao("config/doubao.json","config/session.json");
    doubao.Run();
    return 0;
}