#include "box.h"

const char *trashNames[NUM_TRASH_NAMES] = {
    "Spoon", "Toothbrush", "Rubber band", "Keychain", "Batteries", "Candles", "Stapler",
    "USB Stick", "Tissues", "Remote control", "Coins", "Chewing gum", "Tacks", "Rubber duck", "Highlighter",
    "Ruler", "Pencil", "Bottle cap", "Eraser", "Safety pin", "Screwdriver", "Mirror", "Binder clip",
    "Paper clip", "Carrot", "Apple", "Banana", "Orange", "Grapes", "Peach", "Strawberry", "Raspberry",
    "Blueberry", "Blackberry", "Cherry", "Melon", "Watermelon", "Lime", "Lemon", "Grapefruit", "Cantaloupe",
    "Honeydew", "Pear", "Pineapple", "Apricot", "Fig", "Plum", "Kiwi", "Papaya", "Mango"};

const int prizes[NUM_PRIZES] = {1, 5, 10, 50, 100, 200, 500, 750, 1000, 5000, 10000,
                                25000, 50000, 75000, 100000, 200000, 300000, 400000,
                                500000, 750000, 1000000, 1337};

// Every prize must land in a box, and every box must get something.
_Static_assert(NUM_PRIZES + NUM_TRASH_BOXES == NUM_BOXES,
               "prize table and trash count must together fill NUM_BOXES");

// Seed the PRNG once, from the hardware counter. Without this rand() returns
// the same sequence every boot and the boxes are dealt identically every game.
void boxes_seed_random(void)
{
    srand(TICKS_READ());
}

void format_prize_display_name(char *buffer, int size, int prize_value)
{
    // Escape dollar sign as it's used for font selection in rdpq
    if (prize_value < 1000)
    {
        snprintf(buffer, size, "$$%d", prize_value);
    }
    else if (prize_value < 1000000)
    {
        snprintf(buffer, size, "$$%d,%03d", prize_value / 1000, prize_value % 1000);
    }
    else
    {
        snprintf(buffer, size, "$$%d,%03d,%03d", prize_value / 1000000, 
                (prize_value / 1000) % 1000, prize_value % 1000);
    }
}

void boxes_shuffle(Box *boxes)
{
    // Shuffle the boxes
    for (int i = 0; i < NUM_BOXES; i++)
    {
        int j = rand() % (NUM_BOXES - i) + i;
        Box temp = boxes[i];
        boxes[i] = boxes[j];
        boxes[j] = temp;
    }
}

void boxes_assign_numbers(Box *boxes)
{
    // Number the boxes
    for (int i = 0; i < NUM_BOXES; i++)
    {
        boxes[i].boxNumber = i + 1;
        boxes[i].isOpen = false;
    }
}

void boxes_assign_prizes(Box *boxes)
{
    int prizesIndex = 0;
    char valueBuffer[32]; // Increased buffer size to be safe

    for (int i = 0; i < NUM_BOXES; i++)
    {
        if (i < NUM_TRASH_BOXES)
        {
            boxes[i].prizeValue = 0;
            // Pick a random trash name, avoiding duplicates within one game.
            // These are static strings, so they are never freed.
            int nameIndex;
            bool alreadyUsed;
            do
            {
                nameIndex = rand() % NUM_TRASH_NAMES;
                alreadyUsed = false;
                for (int j = 0; j < i; ++j)
                {
                    if (boxes[j].prizeDisplayName == trashNames[nameIndex])
                    {
                        alreadyUsed = true;
                        break;
                    }
                }
            } while (alreadyUsed);
            boxes[i].prizeDisplayName = trashNames[nameIndex];
        }
        else
        {
            boxes[i].prizeValue = prizes[prizesIndex % NUM_PRIZES];
            // Format prize with proper commas and dollar sign
            format_prize_display_name(valueBuffer, sizeof(valueBuffer), boxes[i].prizeValue);
            boxes[i].prizeDisplayName = strdup(valueBuffer);
            
            // Fallback if strdup fails - use a static placeholder
            if (boxes[i].prizeDisplayName == NULL) {
                boxes[i].prizeDisplayName = "$ERROR";
            }
            
            prizesIndex++;
        }
    }
}

Box *boxes_generate(int boxWidth, int boxHeight, int numRows, int numCols, int gap)
{
    Box *boxes = (Box *)malloc(NUM_BOXES * sizeof(Box));
    if (!boxes) return NULL; // Allocation check

    // Initialize basic fields before assigning prizes/numbers
    for(int i=0; i < NUM_BOXES; ++i) {
        boxes[i].isOpen = false;
        boxes[i].posX = 0;
        boxes[i].posY = 0;
        boxes[i].prizeValue = -1; // Indicate unset
        boxes[i].prizeDisplayName = NULL; // Initialize to NULL
        boxes[i].boxNumber = -1;
    }

    boxes_assign_prizes(boxes);
    boxes_shuffle(boxes);
    boxes_assign_numbers(boxes);

    // Note: Initial positions are calculated later by screen_playing_change_phase

    return boxes;
}

void boxes_recalculate_positions(Box *boxes, int numBoxes, int boxWidth, int boxHeight, int numRows, int numCols, int gap)
{
    if (!boxes || numBoxes <= 0) return;

    // Calculate the total screen width and height
    int totalWidth = numCols * (boxWidth + gap) - gap;
    int totalHeight = numRows * (boxHeight + gap) - gap;

    // Calculate the left and top offsets to center the boxes on the screen
    int leftOffset = (SCREEN_WIDTH - totalWidth) / 2;
    int topOffset = (SCREEN_HEIGHT - totalHeight) / 2;

    // Assign positions. The grid can have more cells than there are boxes (the
    // 4x7 selection grid has 28 cells for 26 boxes), so the loop is bounded by
    // numBoxes too: writing one entry per cell overruns the array.
    int currentBox = 0;
    for (int row = 0; row < numRows && currentBox < numBoxes; row++)
    {
        for (int col = 0; col < numCols && currentBox < numBoxes; col++)
        {
            boxes[currentBox].posX = leftOffset + col * (boxWidth + gap);
            boxes[currentBox].posY = topOffset + row * (boxHeight + gap);
            currentBox++;
        }
    }
}
