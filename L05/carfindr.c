#include <stdio.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>

#define MAX_LIST 32
#define MAX_STACK 64

/* ------------------------------------------------------------------ */
/* Losowanie                                                           */
/* ------------------------------------------------------------------ */

double uniform01(void) // (0,1), bez zera i jedynki
{
	return (rand() + 1.0) / (RAND_MAX + 2.0);
}

int poissonRandom(double lambda) // Borrowed from AI-generated L04 code
{
	if (lambda <= 0.0) return 0;
	if (lambda > 500.0)
	{
		// Knuth's method would underflow here, so Box-Muller and pray to the central limit theorem
		double u1 = uniform01();
		double u2 = uniform01();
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
		product *= uniform01();
	} while (product > limit);
	return k;
}

double nowMs(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

/* ------------------------------------------------------------------ */
/* Piksele                                                             */
/* ------------------------------------------------------------------ */

void getRGB(SDL_Surface *s, int x, int y, Uint8 *r, Uint8 *g, Uint8 *b) // Clanker-made
{
	Uint8 *p = (Uint8*)s->pixels + y * s->pitch + x * s->format->BytesPerPixel;
	Uint32 px = 0;
	memcpy(&px, p, s->format->BytesPerPixel);
	SDL_GetRGB(px, s->format, r, g, b);
}

void putRGB(SDL_Surface *s, int x, int y, Uint8 r, Uint8 g, Uint8 b)
{
	Uint8 *p = (Uint8*)s->pixels + y * s->pitch + x * s->format->BytesPerPixel;
	Uint32 px = SDL_MapRGB(s->format, r, g, b);
	memcpy(p, &px, s->format->BytesPerPixel);
}

Uint8 clamp255(double v)
{
	if (v < 0.0) return 0;
	return v > 255.0 ? 255 : (Uint8)v;
}

// Kryterium "piksel leży na zielonym lakierze": dominuje kanał G w średnim kolorze
// okna (2R+1)x(2R+1). R = 0 to oryginalne PPA_dominantChannel.
int PPA_dominantChannelMean(SDL_Surface *s, int x, int y, int R)
{
	long sumR = 0, sumG = 0, sumB = 0;
	for (int dy = -R; dy <= R; dy++)
		for (int dx = -R; dx <= R; dx++)
		{
			int xx = x + dx, yy = y + dy;
			if (xx < 0 || yy < 0 || xx >= s->w || yy >= s->h) continue;
			Uint8 r, g, b;
			getRGB(s, xx, yy, &r, &g, &b);
			sumR += r; sumG += g; sumB += b;
		}
	return sumG > sumR && sumG > sumB;
}

// Szum śrutowy: P = Poisson(lambda_c * I) / div_c.
// Przy wb = 1 (balans bieli) div_c = lambda_c, czyli średnia jasność się nie zmienia,
// rośnie tylko szum. Przy wb = 0 div_c = średnie lambda, więc kolor się przesuwa
// (np. oświetlenie lampą sodową bez korekcji).
void applyPoissonNoise(SDL_Surface *sur, const double lam[3], int wb)
{
	double mean = (lam[0] + lam[1] + lam[2]) / 3.0;
	double div[3];
	for (int c = 0; c < 3; c++) div[c] = wb ? lam[c] : mean;
	for (int y = 0; y < sur->h; y++)
		for (int x = 0; x < sur->w; x++)
		{
			Uint8 v[3];
			getRGB(sur, x, y, &v[0], &v[1], &v[2]);
			for (int c = 0; c < 3; c++)
				v[c] = clamp255(poissonRandom(lam[c] * v[c]) / div[c]);
			putRGB(sur, x, y, v[0], v[1], v[2]);
		}
}

/* ------------------------------------------------------------------ */
/* Rozkłady punktów                                                    */
/* ------------------------------------------------------------------ */

typedef enum { D_UNIFORM, D_NORMAL, D_CAUCHY, D_GRID } DistType;

typedef struct
{
	DistType type;
	int K, L;          // tylko dla siatki
	char name[32];
} Dist;

// Parametry rozkładów nierównomiernych (dla osi o długości size):
// normalny: mu = size/2, sigma = size/4; Cauchy'ego: mu = size/2, gamma = size/8.
// Oba obcięte do [0, size).
double distCDF(DistType t, double x, int size)
{
	double mu = size / 2.0;
	if (t == D_NORMAL)
	{
		double sigma = size / 4.0;
		return 0.5 * (1.0 + erf((x - mu) / (sigma * sqrt(2.0))));
	}
	if (t == D_CAUCHY)
	{
		double gamma = size / 8.0;
		return 0.5 + atan((x - mu) / gamma) / M_PI;
	}
	return x / size; // równomierny
}

// Prawdopodobieństwo wylosowania kolumny/wiersza m
double distPMF(DistType t, int m, int size)
{
	if (t == D_UNIFORM || t == D_GRID) return 1.0 / size;
	double z = distCDF(t, size, size) - distCDF(t, 0, size);
	return (distCDF(t, m + 1, size) - distCDF(t, m, size)) / z;
}

int distSample(DistType t, int size)
{
	double mu = size / 2.0;
	int m;
	if (t == D_NORMAL)
	{
		double sigma = size / 4.0, x;
		do // Box-Muller + odrzucanie punktów spoza obrazu
		{
			x = mu + sigma * sqrt(-2.0 * log(uniform01())) * cos(2.0 * M_PI * uniform01());
		} while (x < 0.0 || x >= size);
		m = (int)x;
	}
	else if (t == D_CAUCHY)
	{
		// odwrotna dystrybuanta, u ograniczone do [F(0), F(size)) -> zawsze wewnątrz obrazu
		double gamma = size / 8.0;
		double f0 = distCDF(t, 0, size), f1 = distCDF(t, size, size);
		double u = f0 + (f1 - f0) * uniform01();
		m = (int)floor(mu + gamma * tan(M_PI * (u - 0.5)));
	}
	else
	{
		m = (int)(size * (rand() / (RAND_MAX + 1.0)));
	}
	if (m < 0) m = 0;
	if (m >= size) m = size - 1;
	return m;
}

int parseDist(const char *tok, Dist *d)
{
	memset(d, 0, sizeof(*d));
	snprintf(d->name, sizeof(d->name), "%s", tok);
	if (strcmp(tok, "uniform") == 0) d->type = D_UNIFORM;
	else if (strcmp(tok, "normal") == 0) d->type = D_NORMAL;
	else if (strcmp(tok, "cauchy") == 0) d->type = D_CAUCHY;
	else if (sscanf(tok, "grid:%dx%d", &d->K, &d->L) == 2 && d->K > 0 && d->L > 0) d->type = D_GRID;
	else return 0;
	return 1;
}

/* ------------------------------------------------------------------ */
/* Estymatory                                                          */
/* ------------------------------------------------------------------ */

typedef struct
{
	long n, hits;
	double areaNaive;  // W*H*hits/n  - wzór (1) bez zmian
	double areaMC;     // (1/n) * sum I/p - estymator z wagami (importance sampling)
	double timeMs;
} MCResult;

// imgs: P obrazów; pick: 0 = zawsze imgs[0], 1 = losowy obraz dla każdej próbki
// vis != NULL: rysuj punkty (zielony - auto, czerwony - tło)
MCResult monteCarlo(SDL_Surface **imgs, int P, int pick, int R, const Dist *d, long n,
                    SDL_Surface *vis, SDL_Window *win, SDL_Surface *surWin)
{
	MCResult res = {0};
	int W = imgs[0]->w, H = imgs[0]->h;
	double sumW = 0.0;
	if (d->type == D_GRID) n = (long)d->K * d->L;
	res.n = n;
	long refresh = n / 200 > 0 ? n / 200 : 1;

	double t0 = nowMs();
	for (long i = 0; i < n; i++)
	{
		int x, y;
		if (d->type == D_GRID)
		{
			long k = i % d->K, l = i / d->K;
			x = (int)((k + 0.5) * W / d->K);
			y = (int)((l + 0.5) * H / d->L);
		}
		else
		{
			x = distSample(d->type, W);
			y = distSample(d->type, H);
		}
		SDL_Surface *s = imgs[pick ? (int)(P * (rand() / (RAND_MAX + 1.0))) : 0];
		int hit = PPA_dominantChannelMean(s, x, y, R);
		res.hits += hit;
		if (hit) sumW += 1.0 / (distPMF(d->type, x, W) * distPMF(d->type, y, H));

		if (vis)
		{
			if (hit) putRGB(vis, x, y, 0, 255, 0);
			else putRGB(vis, x, y, 255, 0, 0);
			if (win && (i % refresh == 0 || i == n - 1))
			{
				SDL_BlitSurface(vis, NULL, surWin, NULL);
				SDL_UpdateWindowSurface(win);
			}
		}
	}
	res.timeMs = nowMs() - t0;
	res.areaNaive = (double)W * H * res.hits / n;
	res.areaMC = sumW / n;
	return res;
}

// Klasyczna metoda: klasyfikacja wszystkich M x N pikseli
long fullCount(SDL_Surface *s, int R, double *timeMs)
{
	double t0 = nowMs();
	long c = 0;
	for (int y = 0; y < s->h; y++)
		for (int x = 0; x < s->w; x++)
			c += PPA_dominantChannelMean(s, x, y, R);
	if (timeMs) *timeMs = nowMs() - t0;
	return c;
}

// Średnia z P obrazów (ten sam efekt co P-krotnie dłuższa ekspozycja)
SDL_Surface *averageSurfaces(SDL_Surface **imgs, int P)
{
	SDL_Surface *out = SDL_DuplicateSurface(imgs[0]);
	for (int y = 0; y < out->h; y++)
		for (int x = 0; x < out->w; x++)
		{
			double acc[3] = {0, 0, 0};
			for (int p = 0; p < P; p++)
			{
				Uint8 r, g, b;
				getRGB(imgs[p], x, y, &r, &g, &b);
				acc[0] += r; acc[1] += g; acc[2] += b;
			}
			putRGB(out, x, y, clamp255(acc[0] / P + 0.5), clamp255(acc[1] / P + 0.5), clamp255(acc[2] / P + 0.5));
		}
	return out;
}

/* ------------------------------------------------------------------ */

void usage(const char *prog)
{
	printf("Usage: %s <input image> <output images suffix> <random point count> [lambda] [options]\n"
	       "Lambda: controls Poisson noise. Default = 0, no noise\n"
	       "Point count may be a comma separated list, e.g. 100,1000,10000\n"
	       "Options:\n"
	       "  --batch              no window, no delays; print CSV lines to stdout\n"
	       "  --header             (with --batch) print the CSV header first\n"
	       "  --save               save PNG images also in batch mode\n"
	       "  --dist LIST          uniform,normal,cauchy,grid:KxL (default uniform)\n"
	       "  --radius R           averaging window radius, 0 = single pixel (default 3)\n"
	       "  --seed S             random seed (default: time)\n"
	       "  --stack P            use P independent noisy images (default 1)\n"
	       "  --lambda-rgb a,b,c   different lambda per channel (overrides lambda)\n"
	       "  --no-wb              with --lambda-rgb: divide all channels by mean lambda\n", prog);
}

int main(int argc, char *argv[])
{
	if (argc == 2 && strcmp("--help", argv[1]) == 0)
	{
		usage(argv[0]);
		return 0;
	}
	if (argc < 4)
	{
		printf("Incorrect number of arguments: %d\n", argc);
		usage(argv[0]);
		return 1;
	}

	/* --- argumenty --- */
	long points[MAX_LIST]; int nPoints = 0;
	Dist dists[MAX_LIST]; int nDists = 0;
	double lambda = 0.0, lam[3] = {0, 0, 0};
	int batch = 0, header = 0, save = 0, radius = 3, P = 1, wb = 1, rgbLambda = 0;
	unsigned int seed = (unsigned int)time(NULL); // Sue me.

	{
		char buf[512];
		snprintf(buf, sizeof(buf), "%s", argv[3]);
		for (char *tok = strtok(buf, ","); tok && nPoints < MAX_LIST; tok = strtok(NULL, ","))
			points[nPoints++] = atol(tok);
	}
	int argi = 4;
	if (argc > 4 && strncmp(argv[4], "--", 2) != 0)
	{
		lambda = atof(argv[4]);
		argi = 5;
	}
	for (; argi < argc; argi++)
	{
		const char *a = argv[argi];
		const char *next = (argi + 1 < argc) ? argv[argi + 1] : NULL;
		if (strcmp(a, "--batch") == 0) batch = 1;
		else if (strcmp(a, "--header") == 0) header = 1;
		else if (strcmp(a, "--save") == 0) save = 1;
		else if (strcmp(a, "--no-wb") == 0) wb = 0;
		else if (strcmp(a, "--radius") == 0 && next) { radius = atoi(next); argi++; }
		else if (strcmp(a, "--seed") == 0 && next) { seed = (unsigned int)strtoul(next, NULL, 10); argi++; }
		else if (strcmp(a, "--stack") == 0 && next) { P = atoi(next); argi++; }
		else if (strcmp(a, "--lambda-rgb") == 0 && next)
		{
			if (sscanf(next, "%lf,%lf,%lf", &lam[0], &lam[1], &lam[2]) != 3)
			{
				printf("Bad --lambda-rgb value: %s\n", next);
				return 1;
			}
			rgbLambda = 1; argi++;
		}
		else if (strcmp(a, "--dist") == 0 && next)
		{
			char buf[512];
			snprintf(buf, sizeof(buf), "%s", next);
			for (char *tok = strtok(buf, ","); tok && nDists < MAX_LIST; tok = strtok(NULL, ","))
			{
				if (!parseDist(tok, &dists[nDists]))
				{
					printf("Unknown distribution: %s\n", tok);
					return 1;
				}
				nDists++;
			}
			argi++;
		}
		else
		{
			printf("Unknown option: %s\n", a);
			usage(argv[0]);
			return 1;
		}
	}
	if (nDists == 0) parseDist("uniform", &dists[nDists++]);
	if (nPoints == 0) { printf("No point count given\n"); return 1; }
	if (P < 1 || P > MAX_STACK) { printf("--stack must be in 1..%d\n", MAX_STACK); return 1; }
	if (!rgbLambda) lam[0] = lam[1] = lam[2] = lambda;
	int noise = lam[0] > 0.0 || lam[1] > 0.0 || lam[2] > 0.0;
	if (noise && (lam[0] <= 0.0 || lam[1] <= 0.0 || lam[2] <= 0.0))
	{
		printf("All lambdas must be positive\n");
		return 1;
	}
	srand(seed);

	/* --- obraz --- */
	if (SDL_Init(batch ? 0 : SDL_INIT_VIDEO) < 0)
	{
		printf("Error initializing SDL: %s\n", SDL_GetError());
		return 1;
	}
	SDL_Surface *loaded = IMG_Load(argv[1]);
	if (!loaded)
	{
		printf("Error loading image '%s': %s\n", argv[1], SDL_GetError());
		SDL_Quit();
		return 1;
	}
	// Jeden znany format (4 bajty na piksel) niezależnie od pliku wejściowego
	SDL_Surface *surClean = SDL_ConvertSurfaceFormat(loaded, SDL_PIXELFORMAT_ARGB8888, 0);
	SDL_FreeSurface(loaded);
	int W = surClean->w, H = surClean->h;

	SDL_Window *window = NULL;
	SDL_Surface *surWin = NULL;
	if (!batch)
	{
		window = SDL_CreateWindow("Program Carfindr jupi jej!", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, W, H, SDL_WINDOW_SHOWN);
		surWin = SDL_GetWindowSurface(window);
		SDL_BlitSurface(surClean, NULL, surWin, NULL);
		printf("Showing original image.\n");
		SDL_UpdateWindowSurface(window);
		SDL_Delay(1500);
	}

	char poissonFilename[256], sampledFilename[256];
	snprintf(poissonFilename, sizeof(poissonFilename), "poisson_%s", argv[2]);
	snprintf(sampledFilename, sizeof(sampledFilename), "sampled_%s", argv[2]);

	/* --- pole wzorcowe: klasyczne zliczanie na obrazie bez szumu --- */
	long areaTrue = fullCount(surClean, radius, NULL);

	/* --- P zaszumionych obrazów --- */
	SDL_Surface *imgs[MAX_STACK];
	for (int p = 0; p < P; p++)
	{
		imgs[p] = SDL_DuplicateSurface(surClean);
		if (noise) applyPoissonNoise(imgs[p], lam, wb);
	}
	if (noise && !batch) printf("Applying Poisson noise.\n");
	if (noise && (save || !batch)) IMG_SavePNG(imgs[0], poissonFilename);
	if (!batch && noise)
	{
		SDL_BlitSurface(imgs[0], NULL, surWin, NULL);
		SDL_UpdateWindowSurface(window);
		SDL_Delay(1500);
	}

	/* --- klasyczne zliczanie na obrazach zaszumionych --- */
	double tFull;
	long fullFirst = fullCount(imgs[0], radius, &tFull);
	double fullMean = fullFirst;
	if (P > 1)
	{
		for (int p = 1; p < P; p++) fullMean += fullCount(imgs[p], radius, NULL);
		fullMean /= P;
	}
	SDL_Surface *avgImg = NULL;
	long fullAvg = 0;
	if (P > 1)
	{
		avgImg = averageSurfaces(imgs, P);
		fullAvg = fullCount(avgImg, radius, NULL);
	}

	if (batch && header)
		printf("lambda_r,lambda_g,lambda_b,wb,seed,radius,P,strategy,dist,n,hits,area_naive,area_mc,t_mc_ms,area_full,t_full_ms,area_true,W,H\n");

	if (!batch) printf("Beginning the 'Fun Part'.\n");

	/* --- Monte Carlo --- */
	int visualised = 0;
	for (int di = 0; di < nDists; di++)
	{
		int nCount = dists[di].type == D_GRID ? 1 : nPoints;
		for (int ni = 0; ni < nCount; ni++)
		{
			// strategie z punktu 3 instrukcji; dla P = 1 tylko "single"
			const char *strategies[4] = {"single", "", "", ""};
			int nStrat = 1;
			if (P > 1)
			{
				strategies[0] = "avg"; strategies[1] = "sum"; strategies[2] = "one"; strategies[3] = "mix";
				nStrat = 4;
			}
			for (int si = 0; si < nStrat; si++)
			{
				const char *st = strategies[si];
				long n = points[ni];
				MCResult r = {0};
				double areaFull = fullFirst;

				SDL_Surface *vis = NULL;
				if (!visualised && (save || !batch))
					vis = SDL_DuplicateSurface(imgs[0]);

				if (strcmp(st, "single") == 0)
					r = monteCarlo(imgs, 1, 0, radius, &dists[di], n, vis, window, surWin);
				else if (strcmp(st, "avg") == 0)
				{
					// 1. KL prób dla każdego z P obrazów osobno, wyniki uśrednione
					MCResult acc = {0};
					for (int p = 0; p < P; p++)
					{
						MCResult one = monteCarlo(&imgs[p], 1, 0, radius, &dists[di], n, p == 0 ? vis : NULL, window, surWin);
						acc.n += one.n; acc.hits += one.hits;
						acc.areaNaive += one.areaNaive / P; acc.areaMC += one.areaMC / P;
						acc.timeMs += one.timeMs;
					}
					r = acc;
					areaFull = fullMean;
				}
				else if (strcmp(st, "sum") == 0)
				{
					// 2. obrazy uśrednione, z wyniku P*KL próbek
					r = monteCarlo(&avgImg, 1, 0, radius, &dists[di], n * P, vis, window, surWin);
					areaFull = fullAvg;
				}
				else if (strcmp(st, "one") == 0)
				{
					// 3a. jeden obraz wybrany na początku, P*KL próbek
					r = monteCarlo(imgs, 1, 0, radius, &dists[di], n * P, vis, window, surWin);
				}
				else // mix
				{
					// 3b. obraz losowany na nowo przed każdą próbką
					r = monteCarlo(imgs, P, 1, radius, &dists[di], n * P, vis, window, surWin);
					areaFull = fullMean;
				}

				if (vis)
				{
					IMG_SavePNG(vis, sampledFilename);
					SDL_FreeSurface(vis);
					visualised = 1;
				}

				if (batch)
				{
					printf("%g,%g,%g,%d,%u,%d,%d,%s,%s,%ld,%ld,%.2f,%.2f,%.4f,%.2f,%.4f,%ld,%d,%d\n",
					       lam[0], lam[1], lam[2], wb, seed, radius, P, st, dists[di].name,
					       r.n, r.hits, r.areaNaive, r.areaMC, r.timeMs, areaFull, tFull, areaTrue, W, H);
				}
				else
				{
					double ratio = (double)r.hits / r.n;
					printf("[%s, %s, n = %ld] On car: %ld; Not on car: %ld\nRatio: %f\n",
					       dists[di].name, st, r.n, r.hits, r.n - r.hits, ratio);
					printf("Predicted side area of Car (in pixels): %f (naive formula: %f), MC time %.2f ms\n",
					       r.areaMC, r.areaNaive, r.timeMs);
					printf("Full count: %ld px (%.2f ms); noise-free full count: %ld px\n",
					       (long)areaFull, tFull, areaTrue);
				}
			}
		}
	}
	fflush(stdout);

	if (!batch)
	{
		SDL_Delay(1500);
		SDL_DestroyWindow(window);
	}
	for (int p = 0; p < P; p++) SDL_FreeSurface(imgs[p]);
	if (avgImg) SDL_FreeSurface(avgImg);
	SDL_FreeSurface(surClean);
	SDL_Quit();
	return 0;
}
