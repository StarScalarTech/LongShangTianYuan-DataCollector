from pathlib import Path
import sys,subprocess
d=Path(__file__).resolve().parent
p=Path(sys.argv[1]); src=p/'Core/Src'
def part(f,a,b):
 t=(src/f).read_text()
 i=t.index(a)
 return t[i:t.index(b,i)]
shared="""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include "modem_guard.h"
typedef struct {uint32_t jedec_id; void *bus;} W25Q512;
#define W25Q512_CAPACITY (64U*1024*1024)
#define HAL_OK 0
typedef int HAL_StatusTypeDef;
typedef int OSPI_HandleTypeDef;
static uint32_t tick;
static uint32_t HAL_GetTick(void){return tick;}
"""
def build(filename,code,extra=[]):
 (d/(filename+'.c')).write_text(code)
 exe=d/(filename+'.exe')
 subprocess.run([sys.argv[2],'cc','-O2','-UNDEBUG','-I'+str(p/'Core/Inc'),*extra,str(d/(filename+'.c')),'-o',str(exe)],check=True)
 return exe
