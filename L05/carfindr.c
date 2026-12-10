#include <stdio.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>

int poissonRandom(double lambda) // Borrowed from AI-generated L04 code
{
	if (lambda <= 0.0) return 0;
	if (lambda > 500.0)
	{
		// Knuth's method would underflow here, so Box-Muller and pray to the central limit theorem
		double u1 = (rand() + 1.0) / (RAND_MAX + 2.0);
		double u2 = (rand() + 1.0) / (RAND_MAX + 2.0);
		double x = round(lambda + sqrt(lambda) * sqrt(-2.0 * log(u1)) * cos(2.0 * M_PI * u2));
		return (x < 0) ? (0) : ((int)x);
	}
	// Knuth: multiply uniform numbers until the product drops below e^-lambda
	double limit = exp(-lambda);
	double product = 1.0;
	int k = -1;
	do
	{
		k++;
		product *= (rand() + 1.0) / (RAND_MAX + 2.0);
	} while (product > limit);
	return k;
}

// Returns 1 or 0 based on whether the dominant channel at given position is *green*
int PPA_dominantChannel(SDL_Surface *sur, int x, int y)
{
	Uint32 *sourcePixel;
	Uint8 pixelR, pixelG, pixelB;
	sourcePixel = (Uint32*)((Uint8*)(sur->pixels) + sur->pitch * y + sur->format->BytesPerPixel * x);
	SDL_GetRGB(*sourcePixel, sur->format, &pixelR, &pixelG, &pixelB);
	if (pixelG > pixelR && pixelG > pixelB)
	{
		return 1;
	}
	return 0;
}

void applyPoissonNoise(SDL_Surface *sur, double lambda)
{
	Uint32 *sourcePixel;
	Uint8 pixelR, pixelG, pixelB;
	for (int x = 0; x < sur->w; x++)
	{
		for (int y = 0; y < sur->h; y++)
		{
			sourcePixel = (Uint32*)((Uint8*)(sur->pixels) + sur->pitch * y + sur->format->BytesPerPixel * x);
			SDL_GetRGB(*sourcePixel, sur->format, &pixelR, &pixelG, &pixelB);

			pixelR = poissonRandom(lambda * pixelR)/lambda;
			pixelG = poissonRandom(lambda * pixelG)/lambda;
			pixelB = poissonRandom(lambda * pixelB)/lambda;

			*sourcePixel = SDL_MapRGB(sur->format, pixelR, pixelG, pixelB);
		}
		
	}
	
}

int main(int argc, char *argv[])
{
	srand(time(NULL)); // Sue me.
	Uint32 *targetPixel;

	if (argc == 2 && strcmp("--help", argv[1]) == 0)
	{
		printf("Usage: %s <input image> <output images suffix> <random point count> [lambda]\nLambda: controls Poisson noise. Default = 0, no noise\n", argv[0]);
		return 0;
	}
	if (argc < 4 || argc > 5)
	{
		printf("Incorrect number of arguments: %d\n", argc);
		printf("Usage: %s <input image> <output images suffix> <random point count> [lambda]\nLambda: controls Poisson noise. Default = 0, no noise\n", argv[0]);
		return 1;
	}
	
	if ( SDL_Init( SDL_INIT_EVERYTHING ) < 0 ) {
		printf("Error initializing SDL: %s\n", SDL_GetError());
		return 1;
	}

	SDL_Surface *surImage = IMG_Load(argv[1]);
	
	if (!surImage)
	{
		printf("Error loading image '%s': %s\n", argv[1], SDL_GetError());
		SDL_Quit();
		return 1;
	}

	SDL_Window *window = NULL;
	window = SDL_CreateWindow("Program Carfindr jupi jej!", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, surImage->w, surImage->h, SDL_WINDOW_SHOWN);
	SDL_Surface *surWin = SDL_GetWindowSurface(window);

	SDL_BlitSurface(surImage, NULL, surWin, NULL);

	int randomPointCount;
	double lambda = 0.0;
	randomPointCount = atoi(argv[3]);
	if (argc == 5)
	{
		lambda = atof(argv[4]);
	}

	char poissonFilename[100] = "poisson_";
	char sampledFilename[100] = "sampled_";
	strcat(poissonFilename, argv[2]);
	strcat(sampledFilename, argv[2]);

	printf("Showing original image.\n");
	SDL_UpdateWindowSurface(window);
	SDL_Delay(1500);

	if (lambda != 0.0)
	{
		printf("Applying Poisson noise.\n");
		// applyPoissonNoise(surWin, lambda);
		applyPoissonNoise(surImage, lambda);
		SDL_BlitSurface(surImage, NULL, surWin, NULL);
		SDL_UpdateWindowSurface(window);
		IMG_SavePNG(surWin, poissonFilename);
		SDL_Delay(1500);
	}
	
	printf("Beginning the 'Fun Part'.\n");
	int onCar = 0, notOnCar = 0;
	int randX, randY;
	double ratio, predictedArea;

	for (int i = 0; i < randomPointCount; i++)
	{
		randX = rand() % surWin->w;
		randY = rand() % surWin->h;

		targetPixel = (Uint32*)((Uint8*)(surWin->pixels) + surWin->pitch * randY + surWin->format->BytesPerPixel * randX);
		if (PPA_dominantChannel(surImage, randX, randY) == 1)
		{
			onCar++;
			*targetPixel = SDL_MapRGB(surWin->format, 0, 255, 0);
		}
		else
		{
			notOnCar++;
			*targetPixel = SDL_MapRGB(surWin->format, 255, 0, 0);
		}
		SDL_UpdateWindowSurface(window);
	}
	IMG_SavePNG(surWin, sampledFilename);
	ratio = ((double)onCar)/((double)notOnCar);
	predictedArea = ratio * surWin->w * surWin->h;
	printf("On car: %d; Not on car: %d\nRatio: %f\n", onCar, notOnCar, ratio);
	printf("Predicted side area of Car (in pixels): %f\n", predictedArea);
	SDL_Delay(1500);
	
	
	SDL_DestroyWindow(window);
	SDL_Quit();
	return 0;
}