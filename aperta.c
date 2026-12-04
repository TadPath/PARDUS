/******************************************************************************/
/* TadPath Aperta                                                             */
/*                                                                            */
/* Software for the PC (Linux, macOS and MS Windows) to allow it to upload    */
/* images to the PSRAM of the ESP32-S3-based Aperta control Console that      */
/* drives the advanced features of the PUMA TFT-based Spatial Light Modulator */
/* (SLM). This is not to be confused with the ESP32-S3 Devkit C1 C program of */
/* the same name that interfaces to this PC software via a USB connection.    */
/* This program is part of the PUMA microscope and PARDUS robotics control    */
/* open source ecosystem.                                                     */
/*                                                                            */
/* Copyright (c) Dr Paul J. Tadrous 2025-2026   All rights reserved.          */
 /*                                                                          */
  /*                                                                        */
   /*                                                                      */
    /* This program is distributed under the terms of the GNU General     */
    /* Public License (GPL v3 or later).                                  */
    /*                                                                    */
    /* This program is free software: you can redistribute it and/or      */
    /* modify it under the terms of the GNU General Public License as     */
    /* published by the Free Software Foundation, either version 3 of the */
    /* License, or (at your option) any later version.                    */
    /*                                                                    */
    /* This program is distributed in the hope that it will be useful,    */
    /* but WITHOUT ANY WARRANTY; without even the implied warranty of     */
    /* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU   */
    /* General Public License for more details.                           */
    /*                                                                    */
    /* You should have received a copy of the GNU General Public License  */
    /* along with this program. If not, see                               */
    /* <https://www.gnu.org/licenses/>.                                   */
   /*                                                                      */
  /*                                                                        */
 /*                                                                          */
/*                                                                            */
/* Note 1: For Linux compile with gcc using:                                  */
/*         gcc -O2 aperta.c -o aperta                                         */
/*                                                                            */
/* Note 2: For MS Windows compile with gcc in an MSYS2 ucrt64 terminal using: */
/*         gcc -O2 aperta.c -o aperta.exe                                     */
/* The resulting exe can be used in a standard Windows cmd.exe shell without  */
/* the need for any external dlls and without the need for MSYS2 to be        */
/* installed.                                                                 */
/*                                                                            */
/* Note 3: For macOS compile natively or cross-compile:                       */
/*         - Natively on a Mac (requires Xcode Command Line Tools installed): */
/*           clang -O2 aperta.c -o aperta                                     */
/*         - Cross-compiling on Linux using the Zig compiler:                 */
/*           zig cc -O2 -target aarch64-macos aperta.c -o aperta              */
/*         The resulting binary runs natively on Apple Silicon Macs.          */
/*                                                                            */
/* Note 4: I have tested the software on Arch Linux and MS Windows 10 but I   */
/* do not have access to macOS hardware so I cannot verify the macOS binary   */
/* works. I have, however verified that it compiles well with the zig cross   */
/* compiler and have found no errors with a clang-tidy scan of the source     */
/* code on my Linux PC - that is as far as I can go without macOS hardware.   */
/* macOS user's should therefore use the software with particular caution.    */
/*                                                                            */
/*                                                                            */
/* v1.0                                          24.06.2025 - 31.08.2026  PJT */
/*                                                                            */
/******************************************************************************/

// Version number
#define APERTA_VERSION "1.0.0"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <errno.h>
#include <ctype.h>

#if !defined(__unix__) && !defined(__linux__) && !defined(__APPLE__) && defined(_WIN32)
    #define IS_WINDOWS_NATIVE 1
#else
    #define IS_WINDOWS_NATIVE 0
#endif

// Platform conditional inclusions
#if IS_WINDOWS_NATIVE
    #include <windows.h>
#else
    #include <termios.h>
    #include <sys/ioctl.h>
    #ifdef __APPLE__
        #include <dirent.h>
        #include <sys/syslimits.h>
    #endif
#endif

// Macros to expand #defined constant into a string literal
#define STR_(X) #X
#define STR(X) STR_(X)

#ifdef PATH_MAX
    #define PCS_PATH_MAX 4096
    #define SCNFNAME_MAX 4095
#elif defined(MAX_PATH)
    #define PCS_PATH_MAX 260
    #define SCNFNAME_MAX 259
#else
    #if IS_WINDOWS_NATIVE
        #define PCS_PATH_MAX 260
        #define SCNFNAME_MAX 259
    #else
        #define PCS_PATH_MAX 4096
        #define SCNFNAME_MAX 4095
    #endif
#endif



uint8_t generate_version_string(char *vstring, size_t max_len)
// Compiles the software version and padded compile-date into vstring.
// Returns 0 on success, 1 on failure. Does NOT include a newline.
{
    // Capture the static ANSI C compile date macro string ("Mmm DD YYYY")
    const char *compile_date = __DATE__; 
    
    char month_str[4] = {0};
    int day = 0;
    int year = 0;
    int month_num = 1;

    // 1. Extract the string components safely using sscanf
    if (sscanf(compile_date, "%3s %d %d", month_str, &day, &year) != 3) { // NOLINT(bugprone-unchecked-string-to-number-conversion)
        return 1; // Macro formatting extraction mismatch
    }

    // 2. Map the 3-letter month string to its numeric tracking index
    const char *months[] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun", 
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    
    uint8_t month_matched = 0;
    for (int i = 0; i < 12; i++) {
        if (strcmp(month_str, months[i]) == 0) {
            month_num = i + 1;
            month_matched = 1;
            break;
        }
    }
    
    if (!month_matched) {
        return 1; // Month token was unrecognised
    }

    // 3. Extract the last two digits of the year (modulo 100)
    int short_year = year % 100;

    // 4. Directly format into destination array using safe bounding limits.
    // If the formatted string output meets or exceeds max_len, snprintf 
    // will truncate the text safely and return a value >= max_len.
    int formatted_len = snprintf(vstring, max_len, "%s.%02d.%02d.%02d", 
                                 APERTA_VERSION, day, month_num, short_year);

    if (formatted_len < 0 || (size_t)formatted_len >= max_len) {
        return 1; // Targeted buffer space was insufficient or print failed
    }

    return 0; // Success
}

void print_version_string(void)
{
    char verstring[256] = {0};
    
    printf("\n");
    if (generate_version_string(verstring, sizeof(verstring)) == 0) {
        printf("aperta version %s\n", verstring);
    } else {
        // Fallback safety gate in case the compiler macro behaves unexpectedly
        printf("aperta version %s\n", APERTA_VERSION);
    }
    printf("\n");
}



#define IMG_WIDTH   240L
#define IMG_HEIGHT  240L
#define IMG_SIZE    (IMG_WIDTH * IMG_HEIGHT * 2L) // Exactly 115200 bytes
#define ROW_SIZE    (IMG_WIDTH * 2L) 

// Include your exact external BMP structure declaration here
typedef struct {
    int16_t  Type;
    uint32_t FSize;
    int16_t  Res1;
    int16_t  Res2;
    uint32_t Offs;
    uint32_t IHdSize;
    uint32_t Width;
    uint32_t Height;
    int16_t  Planes;
    int16_t  Bitcount;
    uint32_t Compresn;
    uint32_t ImgSize;
    uint32_t Xpixelsm;
    uint32_t Ypixelsm;
    uint32_t ClrsUsed;
    uint32_t ClImport;
} __attribute__((packed)) BMPHead;

// For BMP IO
#define BM8 1 // 8bpp greyscale BMP file
#define BMP 2 // 24bpp colour BMP file
#define WORDSZ    4

int get_bmp(char *fname, unsigned char **cptrgb, int *ht, int *wd, void *cref)
// Read a BMP formatted image from disk.
{
 FILE *fp;
 unsigned int pos,ww,ww3,waw,wspill,row,offdiff,size,size_rgb;
 unsigned char *pad,*diffpad,rpix,bpix;
 BMPHead ImgHead;

 fp = fopen(fname, "rb");
 if (fp == NULL) return 1;
    fread(&(ImgHead.Type),  sizeof(int16_t) , 1, fp);
    fread(&(ImgHead.FSize), sizeof(uint32_t), 1, fp);
    fread(&(ImgHead.Res1),  sizeof(int16_t) , 1, fp);
    fread(&(ImgHead.Res2),  sizeof(int16_t) , 1, fp);
    fread(&(ImgHead.Offs),  sizeof(uint32_t), 1, fp);
    fread(&(ImgHead.IHdSize), sizeof(uint32_t), 1, fp);
    fread(&(ImgHead.Width),   sizeof(uint32_t), 1, fp);
    fread(&(ImgHead.Height),  sizeof(uint32_t), 1, fp);
    fread(&(ImgHead.Planes),  sizeof(int16_t) , 1, fp);
    fread(&(ImgHead.Bitcount), sizeof(int16_t), 1, fp);
    fread(&(ImgHead.Compresn), sizeof(uint32_t), 1, fp);
    fread(&(ImgHead.ImgSize),  sizeof(uint32_t), 1, fp);
    fread(&(ImgHead.Xpixelsm), sizeof(uint32_t), 1, fp);
    fread(&(ImgHead.Ypixelsm), sizeof(uint32_t), 1, fp);
    fread(&(ImgHead.ClrsUsed), sizeof(uint32_t), 1, fp);
    fread(&(ImgHead.ClImport), sizeof(uint32_t), 1, fp);
  *wd=(int)(ImgHead.Width);
  *ht=(int)(ImgHead.Height);
 
 if((unsigned int)(ImgHead.Bitcount)==24) offdiff=ImgHead.Offs-54;
 else if((unsigned int)(ImgHead.Bitcount)==8){
   fread((unsigned char *)cref,sizeof(unsigned char),1024,fp);
   offdiff=ImgHead.Offs-1078;
  } else { fclose(fp); return 2;}
 if((unsigned int)(ImgHead.Compresn)!=0){ fclose(fp); return 2;} 
 // The above should be (ImgHead.Compresn)!=BI_RGB but I don't want to
 // include Windows-specific headers here.

 if(offdiff){
    diffpad=calloc((size_t)offdiff,sizeof(unsigned char));
    if(diffpad==NULL){fclose(fp); return 1;}
    fread(diffpad,sizeof(unsigned char),(size_t)offdiff,fp);
    free(diffpad);
   }
 size=(unsigned int)((*ht)*(*wd));
 ww=(unsigned int)(*wd);
 ww3=ww*3;

 if((unsigned int)(ImgHead.Bitcount)==24) ww=ww3;

 wspill=ww/WORDSZ; waw=WORDSZ*wspill;
 if(waw<ww){
            wspill=WORDSZ-(ww-waw);
            pad=calloc((size_t)wspill,sizeof(unsigned char));
            if(pad==NULL){fclose(fp); return 1;}
           } else wspill=0;

if(ImgHead.Bitcount==24){
 pos=3*size-ww3;
 for(row=0;row<(*ht);row++,pos-=ww3){
    fread((*cptrgb+pos),sizeof(unsigned char),(size_t)ww3,fp);
    if(wspill) fread(pad,sizeof(unsigned char),(size_t)wspill,fp);
   }

} else if(ImgHead.Bitcount==8){
 pos=size-ww;
 for(row=0;row<(*ht);row++,pos-=ww){
    fread((*cptrgb+pos),sizeof(unsigned char),(size_t)ww,fp);
    if(wspill) fread(pad,sizeof(unsigned char),(size_t)wspill,fp);
   }
}
 fclose(fp);
 if(wspill) free(pad); 
 
 // If colour, reverse R and B because BMP is BGR
 size_rgb=size*3;
 if(ImgHead.Bitcount==24){
   for(row=0;row<size_rgb;row+=3){
       bpix=*(*cptrgb+row);
       rpix=*(*cptrgb+row+2);
       *(*cptrgb+row)=rpix;
       *(*cptrgb+row+2)=bpix;
     }
  } 
 
        
 return 0;
}

void pack_rgb24_to_rgb565(const unsigned char *rgb_in, unsigned char *esp_out) {
    int total_pixels = IMG_WIDTH * IMG_HEIGHT;
    int src_idx = 0;
    int dest_idx = 0;

    // Track first pixel values for diagnostic confirmation
#ifdef DEBUG
    printf("[DEBUG] First pixel input RGB: R=%d, G=%d, B=%d\n", rgb_in[0], rgb_in[1], rgb_in[2]);
#endif

    for (int i = 0; i < total_pixels; i++) {
        unsigned char r = rgb_in[src_idx];
        unsigned char g = rgb_in[src_idx + 1];
        unsigned char b = rgb_in[src_idx + 2];

        uint16_t r5 = (r >> 3) & 0x1F;
        uint16_t g6 = (g >> 2) & 0x3F;
        uint16_t b5 = (b >> 3) & 0x1F;

        uint16_t rgb565 = (r5 << 11) | (g6 << 5) | b5;

        esp_out[dest_idx]     = (unsigned char)((rgb565 >> 8) & 0xFF);
        esp_out[dest_idx + 1] = (unsigned char)(rgb565 & 0xFF);

        src_idx += 3;
        dest_idx += 2;
    }
    
    // Track first pixel output transformation value
    uint16_t first_out = (esp_out[0] << 8) | esp_out[1];
#ifdef DEBUG
    printf("[DEBUG] First pixel converted RGB565: 0x%04X (Big-Endian: 0x%02X 0x%02X)\n", first_out, esp_out[0], esp_out[1]);
#endif
}

void To_lower_case(char *cs)
{
 size_t idx;
 int  currc; 
 for(idx=0;idx<strlen(cs);idx++){currc=(int)(cs[idx]);cs[idx]=(char)tolower(currc);}
}

int list_end(const char *path)
{
 char fname[PCS_PATH_MAX];
 if (strlen(path) < 2) return 1;
 snprintf(fname, sizeof(fname), "%s", path);
 To_lower_case(fname); 
 if (!(strcmp(fname, "end"))) return 1;
 return 0;
}

void print_usage_note(char *progname)
{
 printf(
   "\nPUMA Aperta. Copyright (c) 1994-2026 Dr P. J. Tadous"
   "\nThis program is open source free software released under license"
   "\n(GPL v.3 or later) and comes WITHOUT ANY WARRANTY."
   "\nFor the full license see <https://www.gnu.org/licenses/>\n");  

 printf("\nUsage 1: %s <No._Images> <Insertion_point> <inlist> [port]\n",progname);
 printf("\nUsage 2: %s <sole_arg>\n",progname);
 printf("         Where <sole_arg> may be:\n");
 printf("                                  -h (or --help)\n");
 printf("                                  -v (or --version)\n");
 printf("                                  scan\n\n");
 printf("Meaning of the arguments:\n\n");
 printf("<No._Images> - the number of images to upload.\n");
 printf("<Insertion_point> - a number from 0 to 63 indicating where, in the array of 64\n");
 printf("     PSRAM slots in the ESP32, the first uploaded image is to be inserted.\n");
 printf("<inlist> - the list of 24 bpp BMP image files to upload (a plain text file).\n");
 printf("[port]   - the serial port to use for the upload. Omit this to do a scan of\n");
 printf("     ports to find the ESP32 automatically.\n\n");
 printf("scan     - using this word as the sole argument will result in a scan of the\n");
 printf("     ports to find the ESP32 automatically and report that port if it is found\n");
 printf("     but will not upload any images.\n\n");
 return;
}


int main(int argc, char *argv[])
{
#if IS_WINDOWS_NATIVE
    HANDLE hComm;
    DCB dcbSerialParams = {0};
    COMMTIMEOUTS timeouts = {0};
#else
 int fd;
 struct termios tty;
#endif

 int ht = 0, wd = 0;
 void *palette_cref;
 char handshake_reply[8];
 int itmp;
 unsigned char *raw_rgb24_buffer;
 unsigned char esp32_ready_buffer[IMG_SIZE];
 uint8_t metadata[2];
 uint8_t outbound_payload[9]; // For combined invite and metadata packet
 FILE         *fpi;
 char          fname[PCS_PATH_MAX];
 unsigned int  count, invite_bytes;
 char final_port_path[256] = {0}; 


 if(argc!=2 && argc!=4 && argc!=5){
   fprintf(stderr,"\nUsage 1: %s <No._Images> <Insertion_point> <inlist> [port]\n",argv[0]);
   fprintf(stderr,"\nUsage 2: %s <sole_arg>\n",argv[0]);
   fprintf(stderr,"         Where <sole_arg> may be:\n");
   fprintf(stderr,"                                  -h (or --help)\n");
   fprintf(stderr,"                                  -v (or --version)\n");
   fprintf(stderr,"                                  scan\n");
   exit(1);
  }

  // 2. EVALUATE SOLE OPTION EXECUTION PATHS (argc == 2)
  if (argc == 2) {
      if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
          print_usage_note(argv[0]);
          return EXIT_SUCCESS;
      }
      else if (strcmp(argv[1], "-v") == 0 || strcmp(argv[1], "--version") == 0) {
          print_version_string();
          return EXIT_SUCCESS;
      }
      else if (strcmp(argv[1], "scan") == 0) {
          invite_bytes = 7; // Scan only, transmission packet drops metadata fields
      }
      else {
          fprintf(stderr, "[ERROR] Unknown parameter pattern passed: %s\n", argv[1]);
          exit(1);
      }
  } else {
      // argc is 4 or 5: Proceed to parse full data processing pipeline configurations
      invite_bytes = 9; 
  }

 // Prepare the combined handshake invite and metadata packet
 // Pack the handshake string into bytes 0-6
 memcpy(outbound_payload, "PARDapt", 7); // NOLINT(bugprone-not-null-terminated-result)

 if(invite_bytes == 9){
    char *endptr;
    long val;

    val = strtol(argv[1], &endptr, 10);
    // Reject if the string was empty, contained non-numeric text, or overflowed
    if (endptr == argv[1] || *endptr != '\0') {
        fprintf(stderr, "\n[ERROR] Invalid input '%s'. <No._Images> must be a valid integer.\n\n", argv[1]);
        exit(1);
    }
    if (val > 64 || val < 1) {
        fprintf(stderr, "\n%s: <No._Images> must be between 1 and 64 inclusive\n\n", argv[0]);
        exit(1);
    }
    metadata[0] = (uint8_t)val;  // Send val images

    val = strtol(argv[2], &endptr, 10);
    // Reject if the string was empty, contained non-numeric text, or overflowed
    if (endptr == argv[2] || *endptr != '\0') {
        fprintf(stderr, "\n[ERROR] Invalid input '%s'. <Insertion_point> must be a valid integer.\n\n", argv[2]);
        exit(1);
    }
    if (val > 63 || val < 0) {
        fprintf(stderr, "\n%s: <Insertion_point> must be between 0 and 63 inclusive\n\n", argv[0]);
        exit(1);
    }
    metadata[1] = (uint8_t)val;  // Frame store insertion point index.

    fpi=fopen(argv[3],"rb");
    if( fpi == NULL ){
      fprintf(stderr,"\n%s: Could not open image list file",argv[0]);
      exit(1);
     }

    // Pack the 2 metadata bytes immediately behind it into bytes 7-8
    outbound_payload[7] = metadata[0]; 
    outbound_payload[8] = metadata[1];
   
    count=0;
    while(!feof(fpi)){
       fname[0]='\0';
       fscanf(fpi, "%"STR(SCNFNAME_MAX)"s", fname);
       if(list_end(fname)==1) break;
       count++;
       printf("%s = %u\n",fname,count);
      }
    printf("\nFinished counting files: total=%u. Now parsing them...\n",count);
    rewind(fpi);
    
    if(count < metadata[0]){
      fprintf(stderr,"\n%s: There are insufficient images in the list to fulfil your request\n\n",argv[0]);
      exit(1);
     }
       
    raw_rgb24_buffer = malloc(IMG_WIDTH * IMG_HEIGHT * 3);
    palette_cref = malloc(1024);
    if (!raw_rgb24_buffer || !palette_cref) {
        fprintf(stderr, "[ERROR] Memory allocation failure.\n");
        return EXIT_FAILURE;
    }
       printf("[INIT] Buffers alloced\n"); fflush(stdout); 
   
  } // end of  if(invite_bytes == 9) block

    // =========================================================================
    // USER-FRIENDLY PORT CONFIGURATION DECODER
    // =========================================================================
    int is_manual_port = (argc == 5);

    if (is_manual_port) {
        #if IS_WINDOWS_NATIVE
        // If the user typed "COM3" or "com3", fix it automatically to "\\\\.\\COM3"
        if (_strnicmp(argv[4], "COM", 3) == 0 && argv[4][3] != '\\') {
            snprintf(final_port_path, sizeof(final_port_path), "\\\\.\\%s", argv[4]);
        } else {
            strncpy(final_port_path, argv[4], sizeof(final_port_path) - 1);
        }
        #else
        // Linux/macOS raw pass-through (/dev/ttyACM0)
        strncpy(final_port_path, argv[4], sizeof(final_port_path) - 1);
        #endif
        printf("[INIT] Targeted manual interface selected: %s\n", final_port_path);
    } else {
        printf("[SCAN] Probing system for active data pipelines...\n");
    }
    fflush(stdout);

    // --- HARDENED DYNAMIC PORT SCANNING ENGINE ---
    char port_candidate[256]; // Generous allocation room for long filesystem strings
    int port_found = 0;
    int max_scan_attempts = 5; // Will try the whole system sweep 5 times before failing

    for (int attempt = 1; attempt <= max_scan_attempts; attempt++) {

        if(is_manual_port){
            snprintf(port_candidate, sizeof(port_candidate), "%s", final_port_path);
            goto try_to_open_port;  // Note that we skip the Apple 'opendir'
        }

        printf("[SCAN] System sweep attempt %d of %d...\n", attempt, max_scan_attempts); fflush(stdout);

        // =========================================================================
        // UNIFIED PLATFORM LOOP STRUCTURE
        // =========================================================================
        #ifdef __APPLE__
        DIR *dir = opendir("/dev");
        if (!dir) {
            fprintf(stderr, "[ERROR] Critical error accessing /dev mapping directory.\n");
            break;
        }
        struct dirent *entry;
        #define ITERATION_CONDITION ((entry = readdir(dir)) != NULL)
        #else
        int p = 0;
        #define ITERATION_CONDITION (p <= 32) 
        #endif

        // A single unified execution loop that Geany can cleanly parse!
        while (ITERATION_CONDITION) {
            
            #ifdef __APPLE__
            if (strncmp(entry->d_name, "cu.usbmodem", 11) != 0 && 
                strncmp(entry->d_name, "cu.usbserial", 12) != 0) {
                continue; 
            }
            snprintf(port_candidate, sizeof(port_candidate), "/dev/%s", entry->d_name);
            #elif defined(__linux__)
            if (p < 16) {
                snprintf(port_candidate, sizeof(port_candidate), "/dev/ttyACM%d", p);
            } else if (p < 32) {
                snprintf(port_candidate, sizeof(port_candidate), "/dev/ttyUSB%d", p - 16);
            } else {
                // If p is 32, we drop out or continue safely to terminate at p <= 32
                p++; continue; 
            }
            #elif IS_WINDOWS_NATIVE
            snprintf(port_candidate, sizeof(port_candidate), "\\\\.\\COM%d", p); 
            #endif

         try_to_open_port:
            // --- OPEN PORT ---
            #if IS_WINDOWS_NATIVE
            hComm = CreateFile(port_candidate, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
            if (hComm == INVALID_HANDLE_VALUE){
                if(is_manual_port) goto failed_manual_port;
                p++; continue;
            }
            #else
            fd = open(port_candidate, O_RDWR | O_NOCTTY | O_NONBLOCK); 
            if (fd < 0) {
                if(is_manual_port) goto failed_manual_port;
                #ifndef __APPLE__
                p++; 
                #endif
                continue; 
            }
            #endif

            // --- CONFIGURE SERIAL LAYER ---
            #if IS_WINDOWS_NATIVE
            dcbSerialParams.DCBlength = sizeof(dcbSerialParams);
            GetCommState(hComm, &dcbSerialParams);
            dcbSerialParams.BaudRate = 921600;       
            dcbSerialParams.ByteSize = 8;
            dcbSerialParams.StopBits = ONESTOPBIT;
            dcbSerialParams.Parity   = NOPARITY;
            dcbSerialParams.fDtrControl = DTR_CONTROL_DISABLE; 
            dcbSerialParams.fRtsControl = RTS_CONTROL_DISABLE; 
            dcbSerialParams.fBinary = TRUE;          
            dcbSerialParams.fOutX   = FALSE;         
            dcbSerialParams.fInX    = FALSE;         
            SetCommState(hComm, &dcbSerialParams);
            SetCommMask(hComm, 0); 
            timeouts.ReadIntervalTimeout = MAXDWORD;
            SetCommTimeouts(hComm, &timeouts);
            PurgeComm(hComm, PURGE_RXCLEAR | PURGE_TXCLEAR);
            #else
            memset(&tty, 0, sizeof(tty));
            tcgetattr(fd, &tty);
            tty.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
            tty.c_oflag &= ~OPOST;
            tty.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
            tty.c_cflag &= ~(CSIZE | PARENB);
            tty.c_cflag |= CS8;
            tcsetattr(fd, TCSANOW, &tty);
            tcflush(fd, TCIOFLUSH);
            int ser_flags;
            ioctl(fd, TIOCMGET, &ser_flags);
            ser_flags |= TIOCM_DTR | TIOCM_RTS;
            ioctl(fd, TIOCMSET, &ser_flags);
            usleep(100000); 
            tcflush(fd, TCIOFLUSH);
            #endif

            // --- HANDSHAKE CHECK ---
            #if IS_WINDOWS_NATIVE
            DWORD bytes_written = 0;
            if (!WriteFile(hComm, outbound_payload, invite_bytes, &bytes_written, NULL)) {
                CloseHandle(hComm); p++; continue;
            }
            #define READ_OP(buf, size, out) ReadFile(hComm, buf, size, out, NULL)
            #else
            write(fd, outbound_payload, invite_bytes);
            tcdrain(fd);
            #define READ_OP(buf, size, out) read(fd, buf, size)
            #endif

            memset(handshake_reply, 0, 8);
            int reply_bytes = 0;
            int loop_counter = 0;

            while (reply_bytes < 7) {
                #if IS_WINDOWS_NATIVE
                DWORD res = 0;
                if (READ_OP(handshake_reply + reply_bytes, 7 - reply_bytes, &res)) {
                    if (res > 0) reply_bytes += (int)res;
                    else { Sleep(1); loop_counter++; if (loop_counter > 1000) break; }
                } else break;
                #else
                int res = READ_OP(handshake_reply + reply_bytes, 7 - reply_bytes, NULL);
                if (res > 0) { reply_bytes += (int)res; } 
                else { usleep(1000); loop_counter++; if (loop_counter > 1000) break; }
                #endif
            }

            // Validate signature mapping
            if (reply_bytes == 7 && memcmp(handshake_reply, "PARD_OK", 7) == 0) {
                printf("[SUCCESS] Verified active Aperta pipeline on: %s\n", port_candidate); fflush(stdout);
                port_found = 1;

                // CONVERT PORT TO CLEAN BLOCKING MODE
                #if IS_WINDOWS_NATIVE
                timeouts.ReadIntervalTimeout = 0;
                timeouts.ReadTotalTimeoutConstant = 2000; 
                SetCommTimeouts(hComm, &timeouts);
                #else
                int flags = fcntl(fd, F_GETFL, 0);
                fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
                tty.c_cc[VMIN]  = 1;  
                tty.c_cc[VTIME] = 20; 
                tcsetattr(fd, TCSANOW, &tty);
                #endif
            }

            if (!port_found) {
                #if IS_WINDOWS_NATIVE
                CloseHandle(hComm);
                #else
                close(fd);
                #endif
                if (is_manual_port) {
                    failed_manual_port:
                    fprintf(stderr, "[ERROR] Explicit port target %s failed to respond!\n", port_candidate);
                    goto next_attempt;
                }
            } else {
                break; // Connection found! Break out of the ITERATION_CONDITION while loop
            }

            #ifndef __APPLE__
            p++; // Increment our linear channel scanner count safely
            #endif

        } // <-- while (ITERATION_CONDITION) closing brace.

        #undef ITERATION_CONDITION
        #undef READ_OP

        #ifdef __APPLE__
        if(!is_manual_port) closedir(dir);
        #endif

        if (port_found) break; // Break out of attempts loop
        next_attempt:
        if (attempt < max_scan_attempts) {
            printf("[WARN] No responsive target found in this sweep. Sleeping 1 second...\n"); fflush(stdout);
            #if IS_WINDOWS_NATIVE
            Sleep(1000);
            #else
            sleep(1); 
            #endif
        }
    }

    if (!port_found) {
        fprintf(stderr, "[ERROR] Critical connection breakdown: No responsive ESP32-S3 found!\n");
        if (invite_bytes == 9) { free(raw_rgb24_buffer); free(palette_cref); }
        return EXIT_FAILURE;
    }

    // --- CLEANUP CONFIGURATION ---
    #if IS_WINDOWS_NATIVE
    #define WS_CLEANUP() { CloseHandle(hComm); }
    #else
    #define WS_CLEANUP() { close(fd); }
    #endif

 if(invite_bytes==7){ // Scan only, no images to send
    WS_CLEANUP();
    if (port_found) return EXIT_SUCCESS;
   }

 count=0;
 itmp=metadata[1];
 while(!feof(fpi)) {
    fname[0] = '\0';
    if (fscanf(fpi, "%"STR(SCNFNAME_MAX)"s", fname) != 1) break; 
    if(list_end(fname) == 1) break;
    
    printf("Sending image: %s = %u\n", fname, count + 1); fflush(stdout);
    memset(esp32_ready_buffer, 0x00, IMG_SIZE);

    int bmp_status = get_bmp(fname, &raw_rgb24_buffer, &ht, &wd, palette_cref);
    if (bmp_status != 0) {
        fprintf(stderr, "[ERROR] get_bmp failed: %d\n", bmp_status);
        WS_CLEANUP(); free(raw_rgb24_buffer); free(palette_cref);
        return EXIT_FAILURE;
    }

    if(ht!=240 || wd!=240) {
        fprintf(stderr, "[ERROR] All images must have dimensions 240x240 (your image %s has %d x %d)\n", fname,ht,wd);
        WS_CLEANUP(); free(raw_rgb24_buffer); free(palette_cref);
        return EXIT_FAILURE;
    }

    pack_rgb24_to_rgb565(raw_rgb24_buffer, esp32_ready_buffer);

    // --- ROW-BY-ROW TRANSMISSION LOOP ---
    printf("[STREAM] Sending start-of-frame token '*'\n"); fflush(stdout);
    
    #if IS_WINDOWS_NATIVE
    DWORD token_bytes = 0;
    if (!WriteFile(hComm, "*", 1, &token_bytes, NULL)) {
        fprintf(stderr, "[ERROR] Windows failed to write SOF token.\n");
        WS_CLEANUP(); free(raw_rgb24_buffer); free(palette_cref);
        return EXIT_FAILURE;
    }
    #else
    write(fd, "*", 1);
    tcdrain(fd);
    #endif

    printf("[STREAM] Interlocking row data stream...\n"); fflush(stdout);
    for (int y = 0; y < IMG_HEIGHT; y++) {

            #if IS_WINDOWS_NATIVE
            DWORD row_written = 0;
            if (!WriteFile(hComm, esp32_ready_buffer + (y * ROW_SIZE), (DWORD)ROW_SIZE, &row_written, NULL)) {
                fprintf(stderr, "[ERROR] WriteFile failure on row %d.\n", y);
                WS_CLEANUP(); free(raw_rgb24_buffer); free(palette_cref);
                return EXIT_FAILURE;
            }
            #else
            write(fd, esp32_ready_buffer + (y * ROW_SIZE), ROW_SIZE); 
            tcdrain(fd);
            #endif

            // --- NATIVE BLOCKING ACKNOWLEDGEMENT READ ---
            char ack = 0;
            ssize_t read_result = 0;

            #if IS_WINDOWS_NATIVE
            DWORD res = 0;
            // Native blocking read: Blocks up to 2.0 seconds as configured in Part 2
            if (ReadFile(hComm, &ack, 1, &res, NULL)) {
                read_result = (ssize_t)res;
            } else {
                read_result = -1; // Hardware failure
            }
            #else
            // Native blocking read: Blocks up to 2.0 seconds via termios VMIN/VTIME config
            read_result = read(fd, &ack, 1);
            #endif

            // Evaluate the transmission health
            if (read_result <= 0) {
                if (read_result == 0) {
                    fprintf(stderr, "[ERROR] Hardware streaming timeout. ESP32 halted at row %d (No ACK received)!\n", y);
                } else {
                    fprintf(stderr, "[ERROR] Critical driver read failure on row %d.\n", y);
                }
                WS_CLEANUP(); free(raw_rgb24_buffer); free(palette_cref);
                return EXIT_FAILURE;
            }

            if (ack != 'R') {
                fprintf(stderr, "[ERROR] Stream sequence corruption error on row %d (Received byte: 0x%02X / Character: '%c')!\n", y, (unsigned char)ack, isprint(ack) ? ack : '.');
                WS_CLEANUP(); free(raw_rgb24_buffer); free(palette_cref);
                return EXIT_FAILURE;
            }
        }

        printf("[SUCCESS] All 240 rows acknowledged and displayed successfully.\n"); fflush(stdout);

        count++;
        if(count == metadata[0]) break;
        itmp++;
        if(itmp == 64) break; 
    }

    printf("[SUCCESS] Transmission complete. Disengaging pipeline gracefully...\n");
    fflush(stdout);

    WS_CLEANUP();
    free(raw_rgb24_buffer);
    free(palette_cref);
    return EXIT_SUCCESS;
}




