// A source of the fixture project with a function allowed its lines but not its nesting: an error for the nesting
// alone, exit code 1.
namespace game
{

int ListedNested(int x)
{
    int a{1};
    int b{2};
    for (int i{}; i < x; ++i)
        while (x > 0)
            if (x == 3)
                --x;
    return a + b;
}

}  // namespace game
