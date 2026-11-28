#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>
 
const char PAT0=32;
const char PAT1=65;
const char PAT2=66;
const char X=7;
const char Y=6;
 
const char HELP=0x01;
const char COMPUTE=0x02;
const char READ=0x03;
const char SIMU=0x04;
 
char runmode=0x01;
 
char tab[7][6];
char itab[7];
char htab[42];
char h=0;
long double n=0;
 
FILE* fichier = NULL;
 
char check(char p) {
  for (char x=0;x<=X-4;x++) {
      for (char y=0;y<=Y-1;y++) {
          if ( (tab[x][y]==p) && (tab[x+1][y]==p) && (tab[x+2][y]==p) && (tab[x+3][y]==p) ) { /*printf("[-]");*/ return 1;} 
      }
      for (char y=3;y<=Y-1;y++) {
          if ( (tab[x][y]==p) && (tab[x+1][y-1]==p) && (tab[x+2][y-2]==p) && (tab[x+3][y-3]==p) ) { /*printf("[\\]");*/ return 1;} 
      }
  }
  for (char y=0;y<=Y-4;y++) {
      for (char x=0;x<=X-1;x++) {
          if ( (tab[x][y]==p) && (tab[x][y+1]==p) && (tab[x][y+2]==p) && (tab[x][y+3]==p) ){ /*printf("[|]");*/ return 1;} 
      }
      for (char x=0;x<=X-4;x++) {
          if ( (tab[x][y]==p) && (tab[x+1][y+1]==p) && (tab[x+2][y+2]==p) && (tab[x+3][y+3]==p) ) { /*printf("[/]");*/ return 1;} 
      }
  }
  return 0;
}
 
void affichebin(int n)
{ char jex=0;
  for (int i=0 ; i<8 ; i++)
  { jex=n>>(7-i);      
    printf("%d",jex&1);      
  }
}
 
void export(char p) {
  char octal[16]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0}; 
  char reg=0;
 
  if (p==PAT1) octal[15]|=0b01; 
  if (p==PAT2) octal[15]|=0b10; 
 
  for (char i=0; i<42; i++) {  
 
      for (char j=0; j<16; j++) {
          octal[j]=octal[j]<<3;
          reg=octal[j+1]>>5;
          if (j!=15) octal[j]|=reg&7;
      }
 
      switch (htab[i]-48) {
         case -48: reg=0b000; break;
         case 1: reg=0b001; break;
         case 2: reg=0b010; break;
         case 3: reg=0b011; break;
         case 4: reg=0b100; break;
         case 5: reg=0b101; break;
         case 6: reg=0b110; break;
         case 7: reg=0b111; break;
      }
      octal[15]|=reg;
  }
  if (runmode==COMPUTE) {
     for (char j=0; j<16; j++) { affichebin(octal[j]); printf(" "); } printf("\n");
     // for (char j=0; j<16; j++) { printf("%c",octal[j]);} printf("\n"); 
     fichier = fopen("test.cod", "ab");
     if (fichier != NULL) {
        for (char j=0; j<16; j++) { fputc(octal[j],fichier); } 
        fclose(fichier);
     }
  }
  if (runmode==SIMU) n++;
}
 
void import() {
  char octal[16]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0}; 
  char reg=0;
  char p=0;
 
  for (char j=0; j<16; j++) { octal[j]=fgetc(fichier); if (feof(fichier)) return;} 
 
  if (octal[0]&0b01000000) printf("%c",PAT1); 
  if (octal[0]&0b10000000) printf("%c",PAT2); 
 
  for (char j=0; j<16; j++) { affichebin(octal[j]); printf(" "); } printf("\n");
  for (char j=0; j<16; j++) { printf("%c",octal[j]);} printf("\n"); 
}
 
char choix(char r, char p) {
  char ret=0;
  if (itab[r]==Y) return 0; 
  
  tab[r][itab[r]]=p;
  itab[r]++;
  htab[h]=r+49;
  h++;
 
  if (ret=check(p)) { /* for (char y=0;y<=Y-1;y++) { printf("["); for (char x=0;x<=X-1;x++) printf("%c",tab[x][y]); printf("]"); } */ 
                      //printf(" %s\n",htab);
                      export(p);
                    }
           else { if (p==PAT1) p=PAT2; else p=PAT1; 
                  for (char i=0;i<=X-1;i++) if (!ret) choix(i,p);
                }
  h--;
  htab[h]=0;
  itab[r]--;
  tab[r][itab[r]]=PAT0;
}
 
void main(int argc, char *argv[]) {
  char chaine[255] = "";
 
  for (int i=0 ; i<argc ; i++) {
      if (strcmp(argv[i],"-h")==0) { printf("%s [-c|-d|-h]\n",argv[0]);exit(0);}
      if (strcmp(argv[i],"-c")==0) runmode=COMPUTE;
      if (strcmp(argv[i],"-s")==0) runmode=SIMU;
      if (strcmp(argv[i],"-d")==0) runmode=READ;
  }
 
  if ( (runmode==COMPUTE)||(runmode==SIMU) ) {
     for (char x=0;x<=X-1;x++) { for (char y=0;y<=Y-1;y++) { tab[x][y]=PAT0; htab[y*X+x]=0; } itab[x]=0; }
     int status = remove("test.cod");
     for (char x=0;x<=X-1;x++) if (itab[x]<Y) choix(x,PAT1);  
  }
  if (runmode==SIMU) printf("%Lf\n",n);
  if (runmode==READ) {
     fichier = fopen("test.cod", "rb");
     if (fichier != NULL) {
         while (!feof(fichier)) import();
         fclose(fichier);
     } else {
       printf("fichier illisible\n");
     }
  }
  // 111244323314432
  //strcpy(htab,"111244323314432");
  //printf(" %s\n",htab);  
  //export(PAT1); 
}
